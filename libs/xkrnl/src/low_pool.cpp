#include "low_pool.h"

#include <xplat/xplat.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "align.h"

namespace xkrnl::detail {

LowPool::LowPool(size_t capacity) : capacity_(round_up(capacity, xplat_vm_granularity())) {
    base_ = static_cast<uint8_t*>(xplat_vm_reserve(nullptr, capacity_, 1));
    // Read, write and execute: the Xbox CPU has no no-execute bit, and ExAllocatePool memory comes from here.
    if (!base_ || !xplat_vm_commit(base_, capacity_, XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC)) {
        std::fprintf(stderr, "xkrnl: cannot reserve %llu bytes below 2 GB for the kernel pool\n",
                     static_cast<unsigned long long>(capacity_));
        std::abort();
    }
    free_[0] = capacity_;
}

LowPool::LowPool(uint8_t* region, size_t capacity) : base_(region), capacity_(capacity), owns_region_(false) {
    free_[0] = capacity_;
}

LowPool::~LowPool() {
    if (base_ && owns_region_) xplat_vm_release(base_);
}

void* LowPool::alloc(size_t size) {
    // A size above the whole pool can never fit. Checking before rounding also keeps round_up from wrapping to 0
    // on 32-bit hosts, where a guest-chosen size near 4 GB would otherwise "fit" as an empty block.
    if (size == 0 || size > capacity_) return nullptr;
    const size_t length = round_up(size, kAlign);
    std::lock_guard<std::mutex> guard(lock_);
    for (auto it = free_.begin(); it != free_.end(); ++it) {
        if (it->second < length) continue;
        const size_t offset = it->first;
        const size_t available = it->second;
        free_.erase(it);
        if (available > length) free_[offset + length] = available - length;
        used_[offset] = {length, size};
        in_use_ += length;
        std::memset(base_ + offset, 0, length);
        return base_ + offset;
    }
    return nullptr;
}

void LowPool::free(void* p) {
    if (!p) return;
    std::lock_guard<std::mutex> guard(lock_);
    const auto* bytes = static_cast<const uint8_t*>(p);
    const auto block = contains(p) ? used_.find(size_t(bytes - base_)) : used_.end();
    if (block == used_.end()) {
        // Freeing something we did not hand out means kernel state is already corrupt; stop loudly.
        std::fprintf(stderr, "xkrnl: LowPool::free(%p): not a live block\n", p);
        std::abort();
    }
    size_t start = block->first;
    size_t length = block->second.first;
    in_use_ -= length;
    used_.erase(block);
    // Merge with the free block right after this one...
    const auto next = free_.find(start + length);
    if (next != free_.end()) {
        length += next->second;
        free_.erase(next);
    }
    // ...and with the one right before it.
    auto prev = free_.lower_bound(start);
    if (prev != free_.begin()) {
        --prev;
        if (prev->first + prev->second == start) {
            start = prev->first;
            length += prev->second;
            free_.erase(prev);
        }
    }
    free_[start] = length;
}

size_t LowPool::size_of(const void* p) const {
    if (!contains(p)) return 0;
    std::lock_guard<std::mutex> guard(lock_);
    const auto block = used_.find(size_t(static_cast<const uint8_t*>(p) - base_));
    return block == used_.end() ? 0 : block->second.second;
}

bool LowPool::contains(const void* p) const {
    const auto* bytes = static_cast<const uint8_t*>(p);
    return bytes >= base_ && bytes < base_ + capacity_;
}

size_t LowPool::bytes_in_use() const {
    std::lock_guard<std::mutex> guard(lock_);
    return in_use_;
}

}  // namespace xkrnl::detail
