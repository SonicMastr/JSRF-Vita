#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rhi/arena_stats.h"

namespace rhi::detail {

template <typename Allocator>
void reserve_frame_arena(std::vector<uint8_t, Allocator>& arena, size_t bytes) {
    // M15 memory note: nearby title frames reused slightly different ~8 MiB
    // capacities, then needed a replacement while the old buffer was live.
    // MiB size classes let those frames share capacity without a scene limit.
    constexpr size_t quantum = 1u << 20;
    if (bytes >= quantum && bytes <= arena.max_size()) {
        const size_t remainder = bytes % quantum;
        if (remainder != 0) {
            const size_t padding = quantum - remainder;
            bytes = padding <= arena.max_size() - bytes ? bytes + padding : arena.max_size();
        }
    }
    // A cleared frame has no bytes to preserve. Free it before replacement so
    // growth needs one arena's space, while populated frames keep vector's
    // normal byte-preservation and allocation-failure guarantees.
    if (arena.empty() && bytes > arena.capacity() && bytes <= arena.max_size()) {
        std::vector<uint8_t, Allocator> empty(arena.get_allocator());
        empty.swap(arena);
    }
    const size_t capacity_before = arena.capacity();
    const bool populated = !arena.empty();
    arena.reserve(bytes);
    if (arena.capacity() != capacity_before) detail::note_arena_allocation(capacity_before, arena.capacity(), populated);
}

}  // namespace rhi::detail
