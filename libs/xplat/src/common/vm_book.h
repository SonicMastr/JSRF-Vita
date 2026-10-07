#pragma once
// Virtual-memory bookkeeping for a platform that cannot reserve address space without memory behind it: the PS Vita
// (spec M13 §3, M15), whose sceKernelAllocMemBlock returns a block that is backed from the start. There, "reserve"
// allocates the whole block (src/vita/vm.cpp), and commit, decommit and protect change only what this book records, so
// that xplat_vm_query answers as on Windows: runs of pages with one state and protection, inside a reservation, or
// free memory between reservations.
//
// Pure bookkeeping over addresses, not thread-safe (the caller locks), and portable, so it is tested on every host
// (tests/xplat/test_vm_book.cpp). Every range is rounded out to whole pages, as NT rounds VirtualAlloc's.
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

#include "xplat/xplat.h"

namespace xplat {

struct VmRange {
    uintptr_t base;
    size_t size;
};

class VmBook {
public:
    explicit VmBook(size_t page_size) : page_size_(page_size) {}

    // Records the reservation [base, base + size); both are multiples of the page size. False if it overlaps one.
    bool add(uintptr_t base, size_t size, int allocation_prot);
    // Forgets the reservation that starts at `base`, and gives its size. False if no reservation starts there.
    bool remove(uintptr_t base, size_t* size);
    // Commits the pages of [address, address + size) with `prot`. False, changing nothing, unless the pages lie inside
    // one reservation. Appends to `fresh` the runs of pages that were not committed before: committed memory reads as
    // zero, so the caller clears them (pages already committed keep their contents, as on NT).
    bool commit(uintptr_t address, size_t size, int prot, std::vector<VmRange>* fresh);
    // Returns the pages to reserved. False, changing nothing, unless they lie inside one reservation.
    bool decommit(uintptr_t address, size_t size);
    // Changes the protection of committed pages; *old_prot (if not null) receives the first page's. False, changing
    // nothing, unless every page is committed and inside one reservation (NT refuses reserved pages too).
    bool protect(uintptr_t address, size_t size, int prot, int* old_prot);
    // xplat_vm_query's answer for `address`.
    bool query(uintptr_t address, xplat_vm_region* out) const;

private:
    // A page's state: kReserved, or kCommitted plus its XPLAT_VM_* protection bits.
    static constexpr uint8_t kReserved = 0;
    static constexpr uint8_t kCommitted = 0x80;

    struct Reservation {
        size_t size;
        int allocation_prot;
        std::vector<uint8_t> pages;   // one state per page
    };

    // The reservation holding every page of [first, last], and the index of `first` in it; nullptr when none does.
    Reservation* holding(uintptr_t first, uintptr_t last, size_t* index);
    // [address, address + size) rounded out to whole pages, as first and last page addresses. False when size is 0
    // or the range wraps around the address space.
    bool page_span(uintptr_t address, size_t size, uintptr_t* first, uintptr_t* last) const;

    size_t page_size_;
    std::map<uintptr_t, Reservation> reservations_;   // by base address
};

}  // namespace xplat
