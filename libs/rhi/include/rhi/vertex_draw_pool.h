#pragma once
// Allocation-free VertexDrawData (spec M18-D4a item 1, plan Task T2a.1).
//
// Every NV2A draw xd3d8 records owns a VertexDrawData: its program, the constant rows its program binds and the target
// it draws to (vertex_payload.h). Made with the heap that is three allocations a draw (the shared_ptr's control block,
// the object, the rows' vector), 3.17 us a draw on the Vita (S15), and every one takes newlib's heap lock, which the
// Direct3D recorder's back may not take on its draw path (spec M18-D4.6). The pool hands out the same objects from
// slots it reserved when it was made:
//   - one slot holds the shared_ptr's control block, the VertexDrawData and its rows (std::allocate_shared with the
//     pool's allocator), so a draw costs no allocation at all;
//   - two classes of slot: up to kSmallRows rows and up to kFullRows (192, the NV2A's whole constant file, which a
//     program with relative addressing binds);
//   - a draw whose class has no free slot is made on the heap as before, and counted (Stats::heap_fallbacks).
//
// A draw's data outlives the recording that made it: the FrameQueue moves a dropped frame's target passes, draws
// included, into the next frame (FrameList::absorb_resources), and a renderer may keep one. So the pool is never
// rewound with a recording. Each slot goes back when the last shared_ptr to its draw goes, on whichever thread that is.
//
// Threads: one thread at a time makes draws (create_deferred): the game thread while xd3d8 records there, the recorder
// thread in its thread mode. Any thread releases. Each class keeps two free lists: the maker's own (a plain list only it
// touches) and the returned list, a lock-free stack that releasers push onto and the maker empties whole with one
// exchange when its own list runs out. A node is taken off the returned list only by that exchange, never popped one
// by one, so no ABA can arise, and slots are never freed while the pool lives. The pool must outlive every draw it made:
// xd3d8's lives until the process ends.
//
// The result is the same object, with the same values, as VertexDrawData::create_deferred makes: frame lists, frame
// records and every renderer see no difference (tests/rhi/test_vertex_draw_pool.cpp).
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "rhi/vertex_payload.h"

namespace rhi {

class VertexDrawDataPool {
public:
    static constexpr size_t kSmallRows = 32;
    static constexpr size_t kFullRows = 192;
    // How many slots of each class to reserve.
    struct Sizes {
        size_t small_slots = 0;
        size_t full_slots = 0;
    };
    // The bytes one slot of each class takes: the control block, the object and the rows (for the heap ledger).
    static size_t slot_bytes(bool full);

    explicit VertexDrawDataPool(Sizes sizes);
    ~VertexDrawDataPool();
    VertexDrawDataPool(const VertexDrawDataPool&) = delete;
    VertexDrawDataPool& operator=(const VertexDrawDataPool&) = delete;

    // VertexDrawData::create_deferred's contract and result, from a slot when one is free.
    std::shared_ptr<const VertexDrawData> create_deferred(std::shared_ptr<const VertexProgramSnapshot> shader,
                                                          const VertexConstantRegisters& constants, float width,
                                                          float height, float depth_scale, std::string& reason,
                                                          uint64_t constant_generation = 0);

    struct Stats {
        size_t in_use[2] = {};     // [0] small slots, [1] full slots, held by live draws now
        size_t peak[2] = {};       // the most ever held at once
        uint64_t heap_fallbacks = 0;   // draws made on the heap: past kFullRows rows, or no free slot in their class
    };
    // Any thread; a snapshot whose fields may be a release or two apart.
    Stats stats() const;
    Sizes sizes() const { return sizes_; }

    // A free slot on a free list (the first bytes of a slot that no draw holds).
    struct FreeNode {
        FreeNode* next;
    };
    // For the slots' allocator only: `slot` of class `full` comes back (any thread).
    void release(bool full, void* slot) noexcept;

private:
    struct Class {
        unsigned char* storage = nullptr;   // count * slot_bytes, aligned for the control block
        size_t count = 0;
        FreeNode* own = nullptr;            // the maker's list
        std::atomic<FreeNode*> returned{nullptr};   // releasers push here
        std::atomic<uint64_t> taken{0};     // slots handed out (the maker writes it)
        std::atomic<uint64_t> released{0};  // slots come back (any thread)
        std::atomic<size_t> peak{0};
    };
    // A free slot of `c`, or nullptr. The maker only.
    void* take(Class& c);

    Sizes sizes_;
    Class classes_[2];
    std::atomic<uint64_t> heap_fallbacks_{0};
};

}  // namespace rhi
