#include "rhi/arena_stats.h"

#include <atomic>
#include <cstdio>

namespace rhi {
namespace {

struct Counters {
    std::atomic<uint64_t> allocations{0}, fresh_allocations{0}, populated_regrowths{0}, large_allocations{0};
    std::atomic<uint64_t> largest_allocation{0}, largest_coexisting{0};
    std::atomic<uint64_t> frames_pushed{0}, largest_frame_bytes{0}, largest_frame_draws{0}, largest_draw_storage{0};
    std::atomic<uint64_t> frames_over_reservation{0};
    std::atomic<uint64_t> absorbed_frames{0}, absorbed_passes{0}, discarded_passes{0};
    std::atomic<uint64_t> absorbed_bytes{0}, discarded_bytes{0};
};

Counters& counters() {
    static Counters instance;
    return instance;
}

constexpr auto relaxed = std::memory_order_relaxed;

void raise_to(std::atomic<uint64_t>& peak, uint64_t value) {
    uint64_t seen = peak.load(relaxed);
    while (value > seen && !peak.compare_exchange_weak(seen, value, relaxed)) {}
}

unsigned long long kib(uint64_t bytes) { return static_cast<unsigned long long>(bytes >> 10); }
unsigned long long count(uint64_t n) { return static_cast<unsigned long long>(n); }

}  // namespace

ArenaStats arena_stats() {
    const Counters& c = counters();
    ArenaStats s;
    s.allocations = c.allocations.load(relaxed);
    s.fresh_allocations = c.fresh_allocations.load(relaxed);
    s.populated_regrowths = c.populated_regrowths.load(relaxed);
    s.large_allocations = c.large_allocations.load(relaxed);
    s.largest_allocation = c.largest_allocation.load(relaxed);
    s.largest_coexisting = c.largest_coexisting.load(relaxed);
    s.frames_pushed = c.frames_pushed.load(relaxed);
    s.largest_frame_bytes = c.largest_frame_bytes.load(relaxed);
    s.largest_frame_draws = c.largest_frame_draws.load(relaxed);
    s.largest_draw_storage = c.largest_draw_storage.load(relaxed);
    s.frames_over_reservation = c.frames_over_reservation.load(relaxed);
    s.absorbed_frames = c.absorbed_frames.load(relaxed);
    s.absorbed_passes = c.absorbed_passes.load(relaxed);
    s.discarded_passes = c.discarded_passes.load(relaxed);
    s.absorbed_bytes = c.absorbed_bytes.load(relaxed);
    s.discarded_bytes = c.discarded_bytes.load(relaxed);
    return s;
}

void reset_arena_stats() {
    Counters& c = counters();
    for (std::atomic<uint64_t>* counter :
         {&c.allocations, &c.fresh_allocations, &c.populated_regrowths, &c.large_allocations, &c.largest_allocation, &c.largest_coexisting,
          &c.frames_pushed, &c.largest_frame_bytes, &c.largest_frame_draws, &c.largest_draw_storage,
          &c.frames_over_reservation, &c.absorbed_frames, &c.absorbed_passes, &c.discarded_passes, &c.absorbed_bytes,
          &c.discarded_bytes})
        counter->store(0, relaxed);
}

std::string format_arena_stats(const ArenaStats& s) {
    char line[640];
    std::snprintf(line, sizeof line,
                  "rhi arena: %llu allocations (%llu fresh, %llu regrowths of a populated arena, %llu of 1 MiB or more), largest %llu KiB, "
                  "largest old+new %llu KiB; %llu frames, largest %llu KiB of arena and %llu draws (draw vector up to "
                  "%llu KiB), %llu over their reservation; absorbed %llu frames: %llu target passes moved (%llu KiB), "
                  "%llu discarded for want of room (%llu KiB)",
                  count(s.allocations), count(s.fresh_allocations), count(s.populated_regrowths), count(s.large_allocations),
                  kib(s.largest_allocation), kib(s.largest_coexisting), count(s.frames_pushed),
                  kib(s.largest_frame_bytes), count(s.largest_frame_draws), kib(s.largest_draw_storage),
                  count(s.frames_over_reservation), count(s.absorbed_frames), count(s.absorbed_passes),
                  kib(s.absorbed_bytes), count(s.discarded_passes), kib(s.discarded_bytes));
    return line;
}

namespace detail {

void note_arena_allocation(size_t old_capacity, size_t new_capacity, bool populated) {
    Counters& c = counters();
    c.allocations.fetch_add(1, relaxed);
    raise_to(c.largest_allocation, new_capacity);
    if (new_capacity >= (size_t(1) << 20)) c.large_allocations.fetch_add(1, relaxed);
    if (populated) {
        c.populated_regrowths.fetch_add(1, relaxed);
        raise_to(c.largest_coexisting, uint64_t(old_capacity) + new_capacity);
    } else {
        c.fresh_allocations.fetch_add(1, relaxed);
    }
}

void note_frame_pushed(uint64_t arena_bytes, uint64_t draws, uint64_t draw_storage_bytes) {
    Counters& c = counters();
    c.frames_pushed.fetch_add(1, relaxed);
    raise_to(c.largest_frame_bytes, arena_bytes);
    raise_to(c.largest_frame_draws, draws);
    raise_to(c.largest_draw_storage, draw_storage_bytes);
}

void note_frame_over_reservation() { counters().frames_over_reservation.fetch_add(1, relaxed); }

void note_absorption(uint64_t passes_moved, uint64_t passes_discarded, uint64_t bytes_moved, uint64_t bytes_discarded) {
    Counters& c = counters();
    c.absorbed_frames.fetch_add(1, relaxed);
    c.absorbed_passes.fetch_add(passes_moved, relaxed);
    c.discarded_passes.fetch_add(passes_discarded, relaxed);
    c.absorbed_bytes.fetch_add(bytes_moved, relaxed);
    c.discarded_bytes.fetch_add(bytes_discarded, relaxed);
}

}  // namespace detail
}  // namespace rhi
