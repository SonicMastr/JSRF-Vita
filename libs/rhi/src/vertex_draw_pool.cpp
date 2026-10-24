#include "rhi/vertex_draw_pool.h"

#include <algorithm>
#include <cstring>
#include <new>
#include <utility>

namespace rhi {

namespace detail {

// A pool slot's object: the rows first, then the VertexDrawData that points at them. The rows are left uninitialized
// here (no zeroing of up to 3 KB a draw) and filled in the constructor's body: the VertexDrawData constructor only stores
// the pointer.
template <size_t Rows>
struct PooledVertexDrawData {
    std::array<std::array<float, 4>, Rows> rows;
    VertexDrawData data;

    PooledVertexDrawData(std::shared_ptr<const VertexProgramSnapshot> shader, const float (&constants)[192][4],
                         size_t row_count, float width, float height, float depth_scale,
                         const xshader::VertexGlsl* lowering, uint64_t constant_generation)
        : data(std::move(shader), rows.data(), row_count, width, height, depth_scale, lowering, constant_generation) {
        // The same rows create_owned copies: the program's static bindings, in their order.
        // One pass copies the rows and takes the bounded verdict (gather_constant_rows), on the maker's thread.
        const std::vector<uint8_t>& slots = data.shader().lowered().constants;
        data.note_rows(gather_constant_rows(constants, slots.data(), row_count, rows.data()));
    }
};

}  // namespace detail

namespace {

// What std::allocate_shared allocates beyond the object: its control block's counts, virtual table pointer and a copy
// of the allocator. 64 bytes leaves room on every standard library this builds with (the allocator below checks it at
// compile time for the type it is actually asked for).
constexpr size_t kControlBlockAllowance = 64;
// Slots are aligned for anything the control block holds.
constexpr size_t kSlotAlignment = 16;

constexpr size_t round_up(size_t value, size_t multiple) { return (value + multiple - 1) / multiple * multiple; }

template <size_t Rows>
constexpr size_t slot_bytes_of() {
    return round_up(sizeof(detail::PooledVertexDrawData<Rows>) + kControlBlockAllowance, kSlotAlignment);
}
constexpr size_t kSlotBytes[2] = {slot_bytes_of<VertexDrawDataPool::kSmallRows>(),
                                  slot_bytes_of<VertexDrawDataPool::kFullRows>()};

// The allocator std::allocate_shared is given: allocate() hands over the one slot taken for this draw, and deallocate()
// (when the last shared_ptr goes, on any thread) gives it back to the pool. `Rows` names the class.
template <typename T, size_t Rows>
struct SlotAllocator {
    using value_type = T;
    template <typename U>
    struct rebind {
        using other = SlotAllocator<U, Rows>;
    };

    VertexDrawDataPool* pool;
    void* slot;

    SlotAllocator(VertexDrawDataPool* p, void* s) noexcept : pool(p), slot(s) {}
    template <typename U>
    SlotAllocator(const SlotAllocator<U, Rows>& other) noexcept : pool(other.pool), slot(other.slot) {}

    T* allocate(size_t n) {
        static_assert(sizeof(T) <= slot_bytes_of<Rows>(), "the control block and object outgrow their slot");
        static_assert(alignof(T) <= kSlotAlignment, "the control block needs a stricter alignment than a slot has");
        (void)n;   // std::allocate_shared allocates one control block
        return static_cast<T*>(slot);
    }
    void deallocate(T* p, size_t) noexcept { pool->release(Rows == VertexDrawDataPool::kFullRows, p); }

    template <typename U>
    bool operator==(const SlotAllocator<U, Rows>& other) const noexcept { return pool == other.pool; }
    template <typename U>
    bool operator!=(const SlotAllocator<U, Rows>& other) const noexcept { return pool != other.pool; }
};

template <size_t Rows>
std::shared_ptr<const VertexDrawData> make_in(VertexDrawDataPool* pool, void* slot,
                                              std::shared_ptr<const VertexProgramSnapshot> shader,
                                              const float (&constants)[192][4], size_t row_count, float width,
                                              float height, float depth_scale, const xshader::VertexGlsl* lowering,
                                              uint64_t constant_generation) {
    using Object = detail::PooledVertexDrawData<Rows>;
    const std::shared_ptr<Object> object =
        std::allocate_shared<Object>(SlotAllocator<Object, Rows>(pool, slot), std::move(shader), constants, row_count,
                                     width, height, depth_scale, lowering, constant_generation);
    // The aliasing constructor: the draw's shared_ptr owns the slot's object and points at its VertexDrawData.
    return std::shared_ptr<const VertexDrawData>(object, &object->data);
}

}  // namespace

size_t VertexDrawDataPool::slot_bytes(bool full) { return kSlotBytes[full ? 1 : 0]; }

VertexDrawDataPool::VertexDrawDataPool(Sizes sizes) : sizes_(sizes) {
    const size_t counts[2] = {sizes.small_slots, sizes.full_slots};
    for (int k = 0; k < 2; ++k) {
        Class& c = classes_[k];
        c.count = counts[k];
        if (c.count == 0) continue;
        c.storage = static_cast<unsigned char*>(
            ::operator new(c.count * kSlotBytes[k], std::align_val_t(kSlotAlignment)));
        // Every slot starts on the maker's own list, in address order.
        for (size_t i = c.count; i-- > 0;) {
            auto* node = reinterpret_cast<FreeNode*>(c.storage + i * kSlotBytes[k]);
            node->next = c.own;
            c.own = node;
        }
    }
}

VertexDrawDataPool::~VertexDrawDataPool() {
    for (Class& c : classes_)
        if (c.storage) ::operator delete(c.storage, std::align_val_t(kSlotAlignment));
}

void* VertexDrawDataPool::take(Class& c) {
    if (!c.own) c.own = c.returned.exchange(nullptr, std::memory_order_acquire);   // every slot returned since
    FreeNode* node = c.own;
    if (!node) return nullptr;
    c.own = node->next;
    const uint64_t taken = c.taken.load(std::memory_order_relaxed) + 1;
    c.taken.store(taken, std::memory_order_relaxed);
    const size_t in_use = size_t(taken - c.released.load(std::memory_order_relaxed));
    if (in_use > c.peak.load(std::memory_order_relaxed)) c.peak.store(in_use, std::memory_order_relaxed);
    return node;
}

void VertexDrawDataPool::release(bool full, void* slot) noexcept {
    Class& c = classes_[full ? 1 : 0];
    auto* node = static_cast<FreeNode*>(slot);
    FreeNode* head = c.returned.load(std::memory_order_relaxed);
    do {
        node->next = head;
    } while (!c.returned.compare_exchange_weak(head, node, std::memory_order_release, std::memory_order_relaxed));
    c.released.fetch_add(1, std::memory_order_relaxed);
}

std::shared_ptr<const VertexDrawData> VertexDrawDataPool::create_deferred(
    std::shared_ptr<const VertexProgramSnapshot> shader, const VertexConstantRegisters& constants, float width,
    float height, float depth_scale, std::string& reason, uint64_t constant_generation) {
    // create_owned's refusals, in its order, with its reasons.
    reason.clear();
    if (!shader) {
        reason = "vertex snapshot has no program";
        return {};
    }
    if (!VertexDrawData::valid_target(width, height, depth_scale)) {
        reason = "vertex snapshot has invalid target dimensions";
        return {};
    }
    const size_t rows = shader->lowered().constants.size();
    const bool full = rows > kSmallRows;
    void* slot = rows <= kFullRows ? take(classes_[full ? 1 : 0]) : nullptr;
    if (!slot) {
        heap_fallbacks_.fetch_add(1, std::memory_order_relaxed);
        return VertexDrawData::create_deferred(std::move(shader), constants, width, height, depth_scale, reason,
                                               constant_generation);
    }
    // create_owned's deferred lowering: undecided when the snapshot has a bounded program, the strict one otherwise.
    const xshader::VertexGlsl* lowering = shader->bounded_lowering() ? nullptr : &shader->lowered();
    if (full)
        return make_in<kFullRows>(this, slot, std::move(shader), constants.values(), rows, width, height, depth_scale,
                                  lowering, constant_generation);
    return make_in<kSmallRows>(this, slot, std::move(shader), constants.values(), rows, width, height, depth_scale,
                               lowering, constant_generation);
}

VertexDrawDataPool::Stats VertexDrawDataPool::stats() const {
    Stats s;
    for (int k = 0; k < 2; ++k) {
        const Class& c = classes_[k];
        const uint64_t taken = c.taken.load(std::memory_order_relaxed);
        const uint64_t released = c.released.load(std::memory_order_relaxed);
        s.in_use[k] = taken > released ? size_t(taken - released) : 0;
        s.peak[k] = c.peak.load(std::memory_order_relaxed);
    }
    s.heap_fallbacks = heap_fallbacks_.load(std::memory_order_relaxed);
    return s;
}

}  // namespace rhi
