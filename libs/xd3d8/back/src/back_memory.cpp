// The back's own memory (spec M18-D4.6, D4.7; back_memory.h).
#include "xd3d8_back/back_memory.h"

namespace xd3d8::detail {

BackBlock::BackBlock(size_t bytes) : storage_(new std::byte[bytes]), size_(bytes) {}

void* BackBlock::do_allocate(size_t bytes, size_t alignment) {
    // Only the thread that runs packets allocates (one at a time, ordered by the ring), so the bump needs no CAS; the
    // atomics are for the counts other threads read.
    // The address is aligned, not just the offset: the pool resource asks for its chunks at their block size's
    // alignment, which can exceed the storage's own (MSVC's checks it).
    const size_t used = used_.load(std::memory_order_relaxed);
    const uintptr_t base = reinterpret_cast<uintptr_t>(storage_.get());
    const uintptr_t aligned = (base + used + alignment - 1) / alignment * alignment;
    const size_t start = size_t(aligned - base);
    if (start <= size_ && bytes <= size_ - start) {
        used_.store(start + bytes, std::memory_order_relaxed);
        return storage_.get() + start;
    }
    misses_.fetch_add(1, std::memory_order_relaxed);
    return std::pmr::new_delete_resource()->allocate(bytes, alignment);
}

void BackBlock::do_deallocate(void* p, size_t bytes, size_t alignment) {
    const auto* byte = static_cast<const std::byte*>(p);
    if (byte >= storage_.get() && byte < storage_.get() + size_) return;   // the block keeps its bytes
    std::pmr::new_delete_resource()->deallocate(p, bytes, alignment);
}

std::pmr::pool_options BackMemory::options() {
    // Small chunks: the back's containers hold a few nodes each (the light map's), so a chunk of 16 blocks wastes
    // little of the block, and no request larger than 512 bytes takes a pool of its own.
    std::pmr::pool_options o;
    o.max_blocks_per_chunk = 16;
    o.largest_required_pool_block = 512;
    return o;
}

BackMemory::BackMemory(size_t block_bytes) : block_(block_bytes), pool_(options(), &block_) {}

}  // namespace xd3d8::detail
