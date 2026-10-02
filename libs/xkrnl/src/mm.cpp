// Virtual, contiguous and system memory (spec M2 §4.4). Everything comes from xplat reservations below 2 GB.
//
// Protections: the Xbox's Pentium III has no no-execute bit, so every readable page is executable, and the host
// grants execute access with every readable protection. The cache modifiers (PAGE_NOCACHE, PAGE_WRITECOMBINE) only
// matter to the GPU and are dropped. PAGE_GUARD and the copy-on-write protections are not supported.
#include <xplat/xplat.h>

#include "kernel_state.h"
#include "mm_constants.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

uintptr_t round_down(uintptr_t v, size_t a) {
    return v / a * a;
}
uintptr_t round_up(uintptr_t v, size_t a) {
    return (v + a - 1) / a * a;
}

// Xbox PAGE_* to xplat. Returns false for protections the host does not support.
bool to_xplat_prot(ULONG protect, int& prot) {
    switch (protect & 0xFF) {
        case PAGE_NOACCESS: prot = XPLAT_VM_NOACCESS; return true;
        case PAGE_READONLY:
        case PAGE_EXECUTE:
        case PAGE_EXECUTE_READ: prot = XPLAT_VM_READ | XPLAT_VM_EXEC; return true;
        case PAGE_READWRITE:
        case PAGE_EXECUTE_READWRITE: prot = XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC; return true;
        default: return false;
    }
}

// xplat back to Xbox PAGE_*. Execute access is implied on the Xbox, so it does not show.
ULONG to_xbox_prot(int prot) {
    if (prot & XPLAT_VM_WRITE) return PAGE_READWRITE;
    if (prot & XPLAT_VM_READ) return PAGE_READONLY;
    return PAGE_NOACCESS;
}

// The total size of the reservation that starts at `base`: its runs of pages all share that allocation base.
size_t reservation_size(void* base) {
    size_t total = 0;
    xplat_vm_region r{};
    auto* p = static_cast<uint8_t*>(base);
    while (xplat_vm_query(p + total, &r) && r.state != XPLAT_VM_FREE && r.allocation_base == base) total += r.size;
    return total;
}

}  // namespace

PageAllocations::~PageAllocations() {
    for (const auto& [p, length] : sizes_) xplat_vm_release(const_cast<void*>(p));
}

void* PageAllocations::allocate(size_t bytes, int xplat_prot) {
    if (bytes == 0) return nullptr;
    const size_t length = round_up(bytes, xplat_vm_page_size());
    void* p = xplat_vm_reserve(nullptr, length, 1);
    if (!p) return nullptr;
    if (!xplat_vm_commit(p, length, xplat_prot)) {
        xplat_vm_release(p);
        return nullptr;
    }
    std::lock_guard<std::mutex> guard(lock_);
    sizes_[p] = length;
    return p;
}

bool PageAllocations::free(void* p, size_t* length) {
    {
        std::lock_guard<std::mutex> guard(lock_);
        const auto it = sizes_.find(p);
        if (it == sizes_.end()) return false;
        if (length) *length = it->second;
        sizes_.erase(it);
    }
    xplat_vm_release(p);
    return true;
}

size_t PageAllocations::size_of(const void* p) const {
    std::lock_guard<std::mutex> guard(lock_);
    const auto it = sizes_.find(p);
    return it == sizes_.end() ? 0 : it->second;
}

}  // namespace detail

NTSTATUS XBOXAPI NtAllocateVirtualMemory(PVOID* BaseAddress, ULONG_PTR /*ZeroBits*/, SIZE_T* RegionSize,
                                         ULONG AllocationType, ULONG Protect) {
    // ZeroBits asks for an address with that many high bits clear; everything here is below 2 GB already.
    int prot = 0;
    if (!detail::to_xplat_prot(Protect, prot)) return STATUS_INVALID_PAGE_PROTECTION;
    // MEM_TOP_DOWN and MEM_NOZERO are hints: placement is ours to choose, and fresh pages are always zero.
    const ULONG type = AllocationType & ~(MEM_TOP_DOWN | MEM_NOZERO);
    if (*RegionSize == 0 || type == 0 || (type & ~(MEM_RESERVE | MEM_COMMIT)) != 0) return STATUS_INVALID_PARAMETER;
    const size_t page = xplat_vm_page_size();
    uintptr_t base = uintptr_t(*BaseAddress);
    size_t size = *RegionSize;
    if (type & MEM_RESERVE) {
        // NT rules: a reservation starts on an allocation-granularity boundary and covers whole pages.
        const uintptr_t start = base ? detail::round_down(base, xplat_vm_granularity()) : 0;
        const size_t length = base ? detail::round_up(base + size, page) - start : detail::round_up(size, page);
        void* reserved = xplat_vm_reserve(base ? reinterpret_cast<void*>(start) : nullptr, length, 1);
        if (!reserved) return base ? STATUS_CONFLICTING_ADDRESSES : STATUS_NO_MEMORY;
        if ((type & MEM_COMMIT) && !xplat_vm_commit(reserved, length, prot)) {
            xplat_vm_release(reserved);
            return STATUS_NO_MEMORY;
        }
        base = uintptr_t(reserved);
        size = length;
    } else {
        // MEM_COMMIT alone: whole pages inside an existing reservation.
        if (!base) return STATUS_INVALID_PARAMETER;
        const uintptr_t start = detail::round_down(base, page);
        const size_t length = detail::round_up(base + size, page) - start;
        if (!xplat_vm_commit(reinterpret_cast<void*>(start), length, prot)) return STATUS_CONFLICTING_ADDRESSES;
        base = start;
        size = length;
    }
    *BaseAddress = reinterpret_cast<PVOID>(base);
    *RegionSize = size;
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI NtFreeVirtualMemory(PVOID* BaseAddress, SIZE_T* RegionSize, ULONG FreeType) {
    if (FreeType == MEM_RELEASE) {
        // NT rules: releasing frees a whole reservation, so the base must be its start and the size 0.
        xplat_vm_region r{};
        if (!xplat_vm_query(*BaseAddress, &r) || r.state == XPLAT_VM_FREE) return STATUS_MEMORY_NOT_ALLOCATED;
        if (r.allocation_base != *BaseAddress) return STATUS_FREE_VM_NOT_AT_BASE;
        if (*RegionSize != 0) return STATUS_INVALID_PARAMETER;
        const size_t total = detail::reservation_size(*BaseAddress);
        if (!xplat_vm_release(*BaseAddress)) return STATUS_MEMORY_NOT_ALLOCATED;
        *RegionSize = total;
        return STATUS_SUCCESS;
    }
    if (FreeType == MEM_DECOMMIT) {
        const size_t page = xplat_vm_page_size();
        const uintptr_t start = detail::round_down(uintptr_t(*BaseAddress), page);
        const size_t length = detail::round_up(uintptr_t(*BaseAddress) + *RegionSize, page) - start;
        if (!xplat_vm_decommit(reinterpret_cast<void*>(start), length)) return STATUS_MEMORY_NOT_ALLOCATED;
        *BaseAddress = reinterpret_cast<PVOID>(start);
        *RegionSize = length;
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_PARAMETER;
}

NTSTATUS XBOXAPI NtProtectVirtualMemory(PVOID* BaseAddress, SIZE_T* RegionSize, ULONG NewProtect, ULONG* OldProtect) {
    int prot = 0;
    if (!detail::to_xplat_prot(NewProtect, prot)) return STATUS_INVALID_PAGE_PROTECTION;
    const size_t page = xplat_vm_page_size();
    const uintptr_t start = detail::round_down(uintptr_t(*BaseAddress), page);
    const size_t length = detail::round_up(uintptr_t(*BaseAddress) + *RegionSize, page) - start;
    int old = 0;
    if (!xplat_vm_protect(reinterpret_cast<void*>(start), length, prot, &old)) return STATUS_NOT_COMMITTED;
    if (OldProtect) *OldProtect = detail::to_xbox_prot(old);
    *BaseAddress = reinterpret_cast<PVOID>(start);
    *RegionSize = length;
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI NtQueryVirtualMemory(PVOID BaseAddress, MEMORY_BASIC_INFORMATION* MemoryInformation) {
    xplat_vm_region r{};
    if (!xplat_vm_query(BaseAddress, &r)) return STATUS_INVALID_PARAMETER;
    MEMORY_BASIC_INFORMATION& m = *MemoryInformation;
    m.BaseAddress = r.base;
    m.AllocationBase = r.allocation_base;
    m.AllocationProtect = r.state == XPLAT_VM_FREE ? 0 : detail::to_xbox_prot(r.allocation_prot);
    m.RegionSize = r.size;
    m.State = r.state == XPLAT_VM_COMMITTED ? MEM_COMMIT : r.state == XPLAT_VM_RESERVED ? MEM_RESERVE : MEM_FREE;
    m.Protect = r.state == XPLAT_VM_COMMITTED ? detail::to_xbox_prot(r.prot) : 0;
    m.Type = r.state == XPLAT_VM_FREE ? 0 : MEM_PRIVATE;
    return STATUS_SUCCESS;
}

PVOID XBOXAPI MmAllocateContiguousMemoryEx(ULONG NumberOfBytes, ULONG_PTR /*LowestAcceptableAddress*/,
                                           ULONG_PTR /*HighestAcceptableAddress*/, ULONG Alignment,
                                           ULONG ProtectionType) {
    // The address limits are physical-memory limits for the GPU; physical addresses are identity-mapped here
    // (MmGetPhysicalAddress), and only D3D, which the host replaces, cares about them.
    if (Alignment > xplat_vm_granularity()) {
        detail::warn_once("MmAllocateContiguousMemoryEx", Alignment,
                          "alignment above the allocation granularity is not supported; returning NULL");
        return nullptr;
    }
    int prot = 0;
    if (!detail::to_xplat_prot(ProtectionType, prot)) return nullptr;
    // Reservations start on the allocation granularity (64 KB on Windows), which satisfies any smaller alignment.
    return detail::state().pages.allocate(NumberOfBytes, prot);
}

PVOID XBOXAPI MmAllocateContiguousMemory(ULONG NumberOfBytes) {
    return MmAllocateContiguousMemoryEx(NumberOfBytes, 0, 0xFFFFFFFF, 0, PAGE_READWRITE);
}

void XBOXAPI MmFreeContiguousMemory(PVOID BaseAddress) {
    if (!detail::state().pages.free(BaseAddress, nullptr)) {
        detail::log(LogLevel::Error, "MmFreeContiguousMemory(%p): not an allocation of ours", BaseAddress);
    }
}

ULONG_PTR XBOXAPI MmGetPhysicalAddress(PVOID BaseAddress) {
    return reinterpret_cast<ULONG_PTR>(BaseAddress);   // identity: there is no separate physical address space
}

ULONG XBOXAPI MmQueryAllocationSize(PVOID BaseAddress) {
    return ULONG(detail::state().pages.size_of(BaseAddress));
}

// The host never pages memory out and does not survive a reboot, so locking pages and keeping contiguous memory
// across a reboot need nothing.
void XBOXAPI MmLockUnlockBufferPages(PVOID, ULONG, BOOLEAN) {}
void XBOXAPI MmLockUnlockPhysicalPage(ULONG_PTR, BOOLEAN) {}
void XBOXAPI MmPersistContiguousMemory(PVOID, ULONG, BOOLEAN) {}

PVOID XBOXAPI MmAllocateSystemMemory(ULONG NumberOfBytes, ULONG Protect) {
    int prot = 0;
    if (!detail::to_xplat_prot(Protect, prot)) return nullptr;
    return detail::state().pages.allocate(NumberOfBytes, prot);
}

ULONG XBOXAPI MmFreeSystemMemory(PVOID BaseAddress, ULONG /*NumberOfBytes*/) {
    size_t length = 0;
    if (!detail::state().pages.free(BaseAddress, &length)) return 0;
    return ULONG(length / xplat_vm_page_size());   // the number of pages freed
}

void XBOXAPI MmSetAddressProtect(PVOID BaseAddress, ULONG NumberOfBytes, ULONG NewProtect) {
    int prot = 0;
    if (!detail::to_xplat_prot(NewProtect, prot) || !xplat_vm_protect(BaseAddress, NumberOfBytes, prot, nullptr)) {
        detail::warn_once("MmSetAddressProtect", NewProtect, "could not change the protection; left as it was");
    }
}

ULONG XBOXAPI MmQueryAddressProtect(PVOID VirtualAddress) {
    xplat_vm_region r{};
    if (!xplat_vm_query(VirtualAddress, &r) || r.state != XPLAT_VM_COMMITTED) return 0;
    return detail::to_xbox_prot(r.prot);
}

}  // namespace xkrnl
