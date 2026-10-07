#include "common/vm_book.h"

#include <iterator>

namespace xplat {

bool VmBook::page_span(uintptr_t address, size_t size, uintptr_t* first, uintptr_t* last) const {
    if (size == 0) return false;
    const uintptr_t end_byte = address + (size - 1);   // the range's last byte
    if (end_byte < address) return false;              // wraps around the address space
    *first = address - address % page_size_;
    *last = end_byte - end_byte % page_size_;
    return true;
}

VmBook::Reservation* VmBook::holding(uintptr_t first, uintptr_t last, size_t* index) {
    // The reservation starting at or below `first` is the only one that can hold it.
    auto it = reservations_.upper_bound(first);
    if (it == reservations_.begin()) return nullptr;
    --it;
    const uintptr_t base = it->first;
    Reservation& r = it->second;
    if (last - base >= r.size) return nullptr;   // `last` (and maybe `first`) lies past the reservation's end
    *index = (first - base) / page_size_;
    return &r;
}

bool VmBook::add(uintptr_t base, size_t size, int allocation_prot) {
    if (size == 0 || base % page_size_ != 0 || size % page_size_ != 0) return false;
    if (base + (size - 1) < base) return false;
    // It overlaps the reservation that starts at or below its last byte, if that one reaches it.
    auto it = reservations_.upper_bound(base + (size - 1));
    if (it != reservations_.begin()) {
        --it;
        if (it->first + (it->second.size - 1) >= base) return false;
    }
    reservations_[base] = Reservation{size, allocation_prot, std::vector<uint8_t>(size / page_size_, kReserved)};
    return true;
}

bool VmBook::remove(uintptr_t base, size_t* size) {
    const auto it = reservations_.find(base);
    if (it == reservations_.end()) return false;
    *size = it->second.size;
    reservations_.erase(it);
    return true;
}

bool VmBook::commit(uintptr_t address, size_t size, int prot, std::vector<VmRange>* fresh) {
    uintptr_t first = 0, last = 0;
    size_t index = 0;
    if (!page_span(address, size, &first, &last)) return false;
    Reservation* r = holding(first, last, &index);
    if (!r) return false;
    const size_t count = (last - first) / page_size_ + 1;
    const uint8_t state = uint8_t(kCommitted | (prot & (XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC)));
    for (size_t i = 0; i < count; ++i) {
        uint8_t& page = r->pages[index + i];
        if (page == kReserved && fresh) {
            const uintptr_t at = first + i * page_size_;
            // Extend the previous fresh run when this page follows it.
            if (!fresh->empty() && fresh->back().base + fresh->back().size == at) {
                fresh->back().size += page_size_;
            } else {
                fresh->push_back(VmRange{at, page_size_});
            }
        }
        page = state;
    }
    return true;
}

bool VmBook::decommit(uintptr_t address, size_t size) {
    uintptr_t first = 0, last = 0;
    size_t index = 0;
    if (!page_span(address, size, &first, &last)) return false;
    Reservation* r = holding(first, last, &index);
    if (!r) return false;
    const size_t count = (last - first) / page_size_ + 1;
    for (size_t i = 0; i < count; ++i) r->pages[index + i] = kReserved;
    return true;
}

bool VmBook::protect(uintptr_t address, size_t size, int prot, int* old_prot) {
    uintptr_t first = 0, last = 0;
    size_t index = 0;
    if (!page_span(address, size, &first, &last)) return false;
    Reservation* r = holding(first, last, &index);
    if (!r) return false;
    const size_t count = (last - first) / page_size_ + 1;
    for (size_t i = 0; i < count; ++i)
        if (r->pages[index + i] == kReserved) return false;
    if (old_prot) *old_prot = r->pages[index] & ~kCommitted;
    const uint8_t state = uint8_t(kCommitted | (prot & (XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC)));
    for (size_t i = 0; i < count; ++i) r->pages[index + i] = state;
    return true;
}

bool VmBook::query(uintptr_t address, xplat_vm_region* out) const {
    const uintptr_t page = address - address % page_size_;
    auto next = reservations_.upper_bound(page);
    if (next != reservations_.begin()) {
        const auto it = std::prev(next);
        const uintptr_t base = it->first;
        const Reservation& r = it->second;
        if (page - base < r.size) {
            // Inside: the run of pages from this one that share its state.
            size_t index = (page - base) / page_size_;
            const uint8_t state = r.pages[index];
            size_t end = index;
            while (end < r.pages.size() && r.pages[end] == state) ++end;
            out->base = reinterpret_cast<void*>(page);
            out->allocation_base = reinterpret_cast<void*>(base);
            out->size = (end - index) * page_size_;
            out->state = state == kReserved ? XPLAT_VM_RESERVED : XPLAT_VM_COMMITTED;
            out->prot = state == kReserved ? XPLAT_VM_NOACCESS : (state & ~kCommitted);
            out->allocation_prot = r.allocation_prot;
            return true;
        }
    }
    // Free: up to the next reservation, or to the last page of the address space.
    const uintptr_t top_page = ~uintptr_t(0) - (page_size_ - 1);
    const uintptr_t free_end = next != reservations_.end() ? next->first : top_page;
    out->base = reinterpret_cast<void*>(page);
    out->allocation_base = nullptr;
    out->size = free_end > page ? size_t(free_end - page) : page_size_;
    out->state = XPLAT_VM_FREE;
    out->prot = XPLAT_VM_NOACCESS;
    out->allocation_prot = XPLAT_VM_NOACCESS;
    return true;
}

}  // namespace xplat
