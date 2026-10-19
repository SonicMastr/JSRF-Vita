#pragma once
// The back's own memory (spec M18-D4.6 "Memory", D4.7). On the recorder thread an allocation that falls back to
// newlib's heap takes a lock every thread shares, and a thread at 191 holding it could be preempted by any common-queue
// thread; so the back allocates nothing on its draw path once it has warmed up, and counts each kind of allocation that
// would break that from the first frame:
//   - a VertexDrawData the pool had no slot for (rhi::VertexDrawDataPool's heap fallbacks);
//   - a scratch growth: a draw that needed more of the back's scratch (clip vertices, converted indices, the
//     compaction's vectors) than any draw before it, which grows to its peak and is kept;
//   - a block miss: an allocation of the containers the back owns (BackState's light map) that its private block,
//     reserved when the back is made, could not serve.
// After the back has produced frame 600 their sum must be 0 (spec M18-D0 rule 5). The C++17 standard library only.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <memory_resource>

namespace xd3d8::detail {

// The back's private block: a fixed buffer reserved at construction, handed out from its start (memory the containers
// give back is reused by the pool resource above it, not here). An allocation the block cannot serve goes to the heap
// and is counted as a miss.
class BackBlock : public std::pmr::memory_resource {
public:
    explicit BackBlock(size_t bytes);
    BackBlock(const BackBlock&) = delete;
    BackBlock& operator=(const BackBlock&) = delete;

    size_t size() const { return size_; }
    // The block's bytes handed out so far: its peak use, as nothing is handed back to it. Any thread.
    size_t used() const { return used_.load(std::memory_order_relaxed); }
    // Allocations the block could not serve (newlib's heap). Any thread.
    uint64_t misses() const { return misses_.load(std::memory_order_relaxed); }

private:
    void* do_allocate(size_t bytes, size_t alignment) override;
    void do_deallocate(void* p, size_t bytes, size_t alignment) override;
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }

    std::unique_ptr<std::byte[]> storage_;
    size_t size_;
    std::atomic<size_t> used_{0};
    std::atomic<uint64_t> misses_{0};
};

// The block, with an unsynchronized pool resource over it that recycles what the back's containers free: only the
// thread that runs packets allocates from it, one thread at a time (spec M18-D4.6).
class BackMemory {
public:
    // Spec M18-D4.7: the block is sized from the PC's peak use (`back block peak` in the d3d recorder line) x 1.5: at
    // most 1,672 bytes on the six routes with MSVC's pool resource (Windows x64, thread mode), so 4 KiB, which also
    // leaves libstdc++'s pool resource (Linux, the Vita) its own bookkeeping.
    static constexpr size_t kBlockBytes = 4u << 10;

    explicit BackMemory(size_t block_bytes = kBlockBytes);
    BackMemory(const BackMemory&) = delete;
    BackMemory& operator=(const BackMemory&) = delete;

    std::pmr::memory_resource* resource() { return &pool_; }
    const BackBlock& block() const { return block_; }

private:
    static std::pmr::pool_options options();

    BackBlock block_;
    std::pmr::unsynchronized_pool_resource pool_;
};

// The faults line's allocation counts (spec M18-D10): each kind since the first frame, and their sum since the back
// produced frame 600.
struct BackAllocations {
    uint64_t pool_fallbacks = 0;
    uint64_t scratch_growths = 0;
    uint64_t block_misses = 0;
    uint64_t after_frame_600 = 0;
};

}  // namespace xd3d8::detail
