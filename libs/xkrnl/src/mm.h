#pragma once
#include <cstddef>
#include <map>
#include <mutex>

namespace xkrnl::detail {

// Page allocations made by MmAllocateContiguousMemory(Ex) and MmAllocateSystemMemory. Each is its own reservation
// below 2 GB. The table remembers their page-rounded sizes, for MmQueryAllocationSize and the free calls
// (spec M2 §4.4). Thread-safe.
class PageAllocations {
public:
    PageAllocations() = default;
    ~PageAllocations();   // releases whatever the guest never freed
    PageAllocations(const PageAllocations&) = delete;
    PageAllocations& operator=(const PageAllocations&) = delete;

    void* allocate(size_t bytes, int xplat_prot);   // nullptr on failure
    bool free(void* p, size_t* length);             // false if p is not the start of one of ours
    size_t size_of(const void* p) const;            // 0 if p is not the start of one of ours
    bool contains(const void* p) const;             // p lies anywhere inside one of ours

private:
    mutable std::mutex lock_;
    std::map<const void*, size_t> sizes_;
};

}  // namespace xkrnl::detail
