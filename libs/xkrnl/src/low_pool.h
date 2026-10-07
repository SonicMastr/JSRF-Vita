#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <utility>

namespace xkrnl::detail {

// Guest memory for everything the guest can hold a pointer to: fake KPCRs, TLS areas, kernel objects, data exports and
// pool allocations (spec M2 §4.4). Its guest addresses are below 2 GB (the arena's first 32 MB, spec M14-D1): Xbox
// code may treat addresses with the top bit set as kernel addresses, and the fake KPCR keeps them in 32-bit fields.
// The host addresses behind them may be anywhere (xmem's base).
//
// One region of `capacity` bytes is reserved and committed up front. Blocks are handed out first-fit from a free
// list kept outside the region, and merged with free neighbours when released. Every block is 16-byte aligned and
// zero-filled. Thread-safe.
class LowPool {
public:
    // Aborts the process if the region cannot be reserved: nothing works without it.
    explicit LowPool(size_t capacity);
    // A pool over `capacity` bytes at `region` that someone else reserved and committed: the guest arena's first
    // 32 MB (spec M4b-D2, plan ruling R1). The pool neither commits nor releases them.
    LowPool(uint8_t* region, size_t capacity);
    ~LowPool();
    LowPool(const LowPool&) = delete;
    LowPool& operator=(const LowPool&) = delete;

    void* alloc(size_t size);               // nullptr if size is 0 or no free block is big enough
    void free(void* p);                     // p must be a live block from alloc(); nullptr is ignored
    size_t size_of(const void* p) const;    // the size passed to alloc(), or 0 if p is not a live block's start
    bool contains(const void* p) const;     // p lies inside the pool's region
    size_t bytes_in_use() const;            // sum of live blocks, after rounding

private:
    static constexpr size_t kAlign = 16;

    uint8_t* base_ = nullptr;
    size_t capacity_ = 0;
    bool owns_region_ = true;   // false for an external region
    mutable std::mutex lock_;
    std::map<size_t, size_t> free_;                       // offset -> length; sorted, so neighbours are adjacent
    std::map<size_t, std::pair<size_t, size_t>> used_;    // offset -> (length, size the caller asked for)
    size_t in_use_ = 0;
};

}  // namespace xkrnl::detail
