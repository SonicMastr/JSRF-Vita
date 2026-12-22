// Small blocks come from 8 MB chunks, each a heap of its own; a block of 1 MB or more gets memory of its own, given
// back when it is freed. Chunks are kept. The table of ranges is sorted by address, for HostOwns (on every free).
#include "arena.h"

#include <string.h>

#include "os.h"

namespace jet2 {
namespace {

constexpr size_t kChunkBytes = 8 * 1024 * 1024;
constexpr size_t kLargeBytes = 1024 * 1024;
constexpr unsigned kMaxRanges = 512;

struct Range {
    uintptr_t base;
    size_t bytes;
    void* space;  // nullptr: one large block
};

Range g_ranges[kMaxRanges];
unsigned g_count;
size_t g_reserved;
size_t g_free;

struct Lock {
    Lock() { os::arena_lock(); }
    ~Lock() { os::arena_unlock(); }
};

// The index of the first range above address.
unsigned upper(uintptr_t address) {
    unsigned low = 0, high = g_count;
    while (low < high) {
        const unsigned middle = (low + high) / 2;
        if (g_ranges[middle].base <= address)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}

Range* range_of(uintptr_t address) {
    const unsigned after = upper(address);
    if (after == 0) return nullptr;
    Range& range = g_ranges[after - 1];
    return address - range.base < range.bytes ? &range : nullptr;
}

Range* add_range(void* base, size_t bytes, void* space) {
    const unsigned at = upper((uintptr_t)base);
    memmove(&g_ranges[at + 1], &g_ranges[at], (g_count - at) * sizeof(Range));
    g_ranges[at] = {(uintptr_t)base, bytes, space};
    ++g_count;
    g_reserved += bytes;
    return &g_ranges[at];
}

void* from_chunks(size_t bytes) {
    for (unsigned i = 0; i < g_count; ++i) {
        if (!g_ranges[i].space) continue;
        if (void* block = os::mspace_alloc(g_ranges[i].space, bytes)) {
            g_free -= os::mspace_usable(g_ranges[i].space, block);
            return block;
        }
    }
    if (g_count == kMaxRanges) return nullptr;
    void* base = os::block_alloc(kChunkBytes);
    if (!base) return nullptr;
    void* space = os::mspace_create(base, kChunkBytes);
    if (!space) {
        os::block_free(base);
        return nullptr;
    }
    add_range(base, kChunkBytes, space);
    g_free += kChunkBytes;
    void* block = os::mspace_alloc(space, bytes);
    if (block) g_free -= os::mspace_usable(space, block);
    return block;
}

}  // namespace

void* arena_alloc(size_t bytes) {
    if (bytes == 0) bytes = 1;
    Lock lock;
    if (bytes >= kLargeBytes) {
        if (g_count == kMaxRanges) return nullptr;
        void* base = os::block_alloc(bytes);  // zeroed
        if (!base) return nullptr;
        add_range(base, bytes, nullptr);
        return base;
    }
    void* block = from_chunks(bytes);
    if (block) memset(block, 0, bytes);
    return block;
}

void arena_free(void* block) {
    Lock lock;
    Range* range = range_of((uintptr_t)block);
    if (!range) return;
    if (range->space) {
        g_free += os::mspace_usable(range->space, block);
        os::mspace_free(range->space, block);
        return;
    }
    g_reserved -= range->bytes;
    os::block_free(block);
    const unsigned at = (unsigned)(range - g_ranges);
    memmove(&g_ranges[at], &g_ranges[at + 1], (g_count - at - 1) * sizeof(Range));
    --g_count;
}

bool arena_owns(const void* address) {
    Lock lock;
    return range_of((uintptr_t)address) != nullptr;
}

HANDLE arena_heap() { return (HANDLE)(intptr_t)2; }

size_t arena_reserved() {
    Lock lock;
    return g_reserved;
}

size_t arena_free_bytes() {
    Lock lock;
    return g_free;
}

}  // namespace jet2
