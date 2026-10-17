#include "rhi/arena_stats.h"

#include <atomic>
#include <cstdio>

namespace rhi {
namespace {

struct Counters {
    std::atomic<uint64_t> allocations{0}, fresh_allocations{0}, populated_regrowths{0};
    std::atomic<uint64_t> largest_allocation{0}, largest_coexisting{0};
    std::atomic<uint64_t> absorbed_frames{0}, absorbed_passes{0}, superseded_passes{0}, discarded_passes{0};
    std::atomic<uint64_t> absorbed_bytes{0}, discarded_bytes{0};
};

Counters& counters() {
    static Counters instance;
    return instance;
}

void raise_to(std::atomic<uint64_t>& peak, uint64_t value) {
    uint64_t seen = peak.load(std::memory_order_relaxed);
    while (value > seen && !peak.compare_exchange_weak(seen, value, std::memory_order_relaxed)) {}
}

constexpr auto relaxed = std::memory_order_relaxed;

}  // namespace

ArenaStats arena_stats() {
    const Counters& c = counters();
    ArenaStats s;
    s.allocations = c.allocations.load(relaxed);
    s.fresh_allocations = c.fresh_allocations.load(relaxed);
    s.populated_regrowths = c.populated_regrowths.load(relaxed);
    s.largest_allocation = c.largest_allocation.load(relaxed);
    s.largest_coexisting = c.largest_coexisting.load(relaxed);
    s.absorbed_frames = c.absorbed_frames.load(relaxed);
    s.absorbed_passes = c.absorbed_passes.load(relaxed);
    s.superseded_passes = c.superseded_passes.load(relaxed);
    s.discarded_passes = c.discarded_passes.load(relaxed);
    s.absorbed_bytes = c.absorbed_bytes.load(relaxed);
    s.discarded_bytes = c.discarded_bytes.load(relaxed);
    return s;
}

void reset_arena_stats() {
    Counters& c = counters();
    for (std::atomic<uint64_t>* counter :
         {&c.allocations, &c.fresh_allocations, &c.populated_regrowths, &c.largest_allocation, &c.largest_coexisting,
          &c.absorbed_frames, &c.absorbed_passes, &c.superseded_passes, &c.discarded_passes, &c.absorbed_bytes,
          &c.discarded_bytes})
        counter->store(0, relaxed);
}

std::string format_arena_stats(const ArenaStats& s) {
    char line[384];
    std::snprintf(line, sizeof line,
                  "rhi arena: %llu allocations (%llu fresh, %llu regrowths of a populated arena), largest %llu KiB, "
                  "largest old+new %llu KiB; absorbed %llu frames: %llu target passes moved (%llu KiB), %llu superseded, "
                  "%llu discarded for want of room (%llu KiB)",
                  (unsigned long long)s.allocations, (unsigned long long)s.fresh_allocations,
                  (unsigned long long)s.populated_regrowths, (unsigned long long)(s.largest_allocation >> 10),
                  (unsigned long long)(s.largest_coexisting >> 10), (unsigned long long)s.absorbed_frames,
                  (unsigned long long)s.absorbed_passes, (unsigned long long)(s.absorbed_bytes >> 10),
                  (unsigned long long)s.superseded_passes, (unsigned long long)s.discarded_passes,
                  (unsigned long long)(s.discarded_bytes >> 10));
    return line;
}

namespace detail {

void note_arena_allocation(size_t old_capacity, size_t new_capacity, bool populated) {
    Counters& c = counters();
    c.allocations.fetch_add(1, relaxed);
    raise_to(c.largest_allocation, new_capacity);
    if (populated) {
        c.populated_regrowths.fetch_add(1, relaxed);
        raise_to(c.largest_coexisting, uint64_t(old_capacity) + new_capacity);
    } else {
        c.fresh_allocations.fetch_add(1, relaxed);
    }
}

void note_absorption(uint64_t passes_moved, uint64_t passes_superseded, uint64_t passes_discarded,
                     uint64_t bytes_moved, uint64_t bytes_discarded) {
    Counters& c = counters();
    c.absorbed_frames.fetch_add(1, relaxed);
    c.absorbed_passes.fetch_add(passes_moved, relaxed);
    c.superseded_passes.fetch_add(passes_superseded, relaxed);
    c.discarded_passes.fetch_add(passes_discarded, relaxed);
    c.absorbed_bytes.fetch_add(bytes_moved, relaxed);
    c.discarded_bytes.fetch_add(bytes_discarded, relaxed);
}

}  // namespace detail
}  // namespace rhi
