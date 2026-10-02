// Virtual, contiguous and system memory (spec M2 §4.4). Everything comes from xplat reservations below 2 GB.
//
// Protections: the Xbox's Pentium III has no no-execute bit, so every readable page is executable, and the host
// grants execute access with every readable protection. The cache modifiers (PAGE_NOCACHE, PAGE_WRITECOMBINE) only
// matter to the GPU and are dropped. PAGE_GUARD is not implemented: Nt* functions return STATUS_NOT_IMPLEMENTED and
// Mm* functions fail (M2-D7), each with a warn_once. The copy-on-write protections and any other bit are
// unsupported here and give STATUS_INVALID_PAGE_PROTECTION (or a failure from the Mm* functions).
//
// Address range: guest addresses at or above 0x80000000 are kernel addresses on the Xbox (spec M2 §4.4), so every
// Nt*VirtualMemory call that takes an address refuses a range that is not entirely below 2 GB. That check also stops
// a 32-bit `base + size` from wrapping around before it is rounded up to pages. (NtQueryVirtualMemory takes one
// address and checks that. MmSetAddressProtect applies the same range rule and also leaves the kernel's pool alone.)
#include <xplat/xplat.h>

#include "align.h"
#include "kernel_state.h"
#include "mm_constants.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

// The range [base, base + size) lies entirely below 2 GB. Written so that nothing can overflow.
bool in_guest_range(uintptr_t base, size_t size) {
    return base < kGuestAddressLimit && size <= kGuestAddressLimit - base;
}

enum class ProtectParse { Ok, Invalid, Unsupported };

// Xbox PAGE_* to xplat. Unsupported means a valid Xbox protection the host does not implement (PAGE_GUARD).
ProtectParse parse_protect(ULONG protect, int& prot) {
    constexpr ULONG kDroppedModifiers = PAGE_NOCACHE | PAGE_WRITECOMBINE;
    const ULONG modifiers = protect & ~ULONG(0xFF);
    if ((modifiers & ~(PAGE_GUARD | kDroppedModifiers)) != 0) return ProtectParse::Invalid;
    switch (protect & 0xFF) {
        case PAGE_NOACCESS: prot = XPLAT_VM_NOACCESS; break;
        case PAGE_READONLY:
        case PAGE_EXECUTE:
        case PAGE_EXECUTE_READ: prot = XPLAT_VM_READ | XPLAT_VM_EXEC; break;
        case PAGE_READWRITE:
        case PAGE_EXECUTE_READWRITE: prot = XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC; break;
        default: return ProtectParse::Invalid;
    }
    return (modifiers & PAGE_GUARD) != 0 ? ProtectParse::Unsupported : ProtectParse::Ok;
}

// parse_protect for the Nt* functions: STATUS_SUCCESS, or the status to return (with a warning for PAGE_GUARD).
NTSTATUS nt_protection(const char* function, ULONG protect, int& prot) {
    switch (parse_protect(protect, prot)) {
        case ProtectParse::Ok: return STATUS_SUCCESS;
        case ProtectParse::Unsupported:
            warn_once(function, protect, "PAGE_GUARD is not supported; returning STATUS_NOT_IMPLEMENTED");
            return STATUS_NOT_IMPLEMENTED;
        case ProtectParse::Invalid: break;
    }
    return STATUS_INVALID_PAGE_PROTECTION;
}

// parse_protect for the Mm* functions, which have no status to return: false (after a warning) means "fail".
bool mm_protection(const char* function, ULONG protect, int& prot) {
    const ProtectParse parsed = parse_protect(protect, prot);
    if (parsed == ProtectParse::Ok) return true;
    warn_once(function, protect,
              parsed == ProtectParse::Unsupported ? "PAGE_GUARD is not supported; the call fails"
                                                  : "unsupported protection; the call fails");
    return false;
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

// Memory that other parts of the kernel own must not be given back through NtFreeVirtualMemory: it would be released
// a second time later (PageAllocations at kernel exit, the pool's region on destruction). On the Xbox this memory is
// above 0x80000000, so NtFreeVirtualMemory refuses it there too.
bool owned_by_kernel(const void* address) {
    KernelState& k = state();
    return k.pages.contains(address) || k.pool.contains(address);
}

// MEM_DECOMMIT, and MEM_RELEASE of part of an allocation (see NtFreeVirtualMemory): decommits the pages from
// `address` up to `address + size`, or, when size is 0, up to the end of the reservation (NT's meaning of 0).
// The range must lie inside one reservation. Reports the page-rounded range through the two out parameters.
NTSTATUS decommit_pages(uintptr_t address, size_t size, PVOID* base_out, SIZE_T* size_out) {
    xplat_vm_region r{};
    if (!xplat_vm_query(reinterpret_cast<void*>(address), &r) || r.state == XPLAT_VM_FREE) {
        return STATUS_MEMORY_NOT_ALLOCATED;
    }
    const size_t page = xplat_vm_page_size();
    const uintptr_t reservation_end = uintptr_t(r.allocation_base) + reservation_size(r.allocation_base);
    const uintptr_t start = round_down(address, page);
    const uintptr_t end = size == 0 ? reservation_end : round_up(address + size, page);
    if (end > reservation_end) return STATUS_MEMORY_NOT_ALLOCATED;
    if (!xplat_vm_decommit(reinterpret_cast<void*>(start), end - start)) return STATUS_MEMORY_NOT_ALLOCATED;
    *base_out = reinterpret_cast<PVOID>(start);
    *size_out = end - start;
    return STATUS_SUCCESS;
}

}  // namespace

PageAllocations::~PageAllocations() {
    for (const auto& [p, length] : sizes_) xplat_vm_release(const_cast<void*>(p));
}

void* PageAllocations::allocate(size_t bytes, int xplat_prot) {
    // The upper limit is checked before rounding: rounding a size near 4 GB up to a whole page wraps to 0 in 32 bits.
    if (bytes == 0 || bytes > kGuestAddressLimit) return nullptr;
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

bool PageAllocations::contains(const void* p) const {
    std::lock_guard<std::mutex> guard(lock_);
    auto it = sizes_.upper_bound(p);   // the first allocation that starts after p
    if (it == sizes_.begin()) return false;
    --it;                              // the last one that starts at or before p
    return static_cast<const uint8_t*>(p) < static_cast<const uint8_t*>(it->first) + it->second;
}

}  // namespace detail

NTSTATUS XBOXAPI NtAllocateVirtualMemory(PVOID* BaseAddress, ULONG_PTR ZeroBits, SIZE_T* RegionSize,
                                         ULONG AllocationType, ULONG Protect) {
    // ZeroBits asks for an address with that many high bits clear. Everything here is below 2 GB, so the top bit is
    // always clear, which satisfies 0 and 1; asking for more would need a lower address range.
    if (ZeroBits > 1) {
        detail::warn_once("NtAllocateVirtualMemory", uint32_t(ZeroBits),
                          "ZeroBits above 1 is not supported; returning STATUS_NOT_IMPLEMENTED");
        return STATUS_NOT_IMPLEMENTED;
    }
    int prot = 0;
    const NTSTATUS protection = detail::nt_protection("NtAllocateVirtualMemory", Protect, prot);
    if (protection != STATUS_SUCCESS) return protection;
    // MEM_TOP_DOWN and MEM_NOZERO are hints: placement is ours to choose, and fresh pages are always zero.
    const ULONG type = AllocationType & ~(MEM_TOP_DOWN | MEM_NOZERO);
    // A valid flag the host cannot honor is a gap to report (M2-D7); a bit that means nothing is just invalid.
    if ((type & MEM_RESET) != 0) {
        detail::warn_once("NtAllocateVirtualMemory", AllocationType,
                          "MEM_RESET is not supported; returning STATUS_NOT_IMPLEMENTED");
        return STATUS_NOT_IMPLEMENTED;
    }
    if (*RegionSize == 0 || type == 0 || (type & ~(MEM_RESERVE | MEM_COMMIT)) != 0) return STATUS_INVALID_PARAMETER;
    const size_t page = xplat_vm_page_size();
    uintptr_t base = uintptr_t(*BaseAddress);
    size_t size = *RegionSize;
    if (!detail::in_guest_range(base, size)) return STATUS_INVALID_PARAMETER;
    // NT treats MEM_COMMIT without a base address as reserve and commit in one go. The game's XAPI heap relies on
    // that for large blocks (xapi__FUN_001497DC, call at 0x00149E4A: BaseAddress NULL, MEM_COMMIT [| MEM_NOZERO]).
    if ((type & MEM_RESERVE) != 0 || base == 0) {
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
    if (FreeType != MEM_RELEASE && FreeType != MEM_DECOMMIT) return STATUS_INVALID_PARAMETER;
    const uintptr_t address = uintptr_t(*BaseAddress);
    if (!detail::in_guest_range(address, *RegionSize)) return STATUS_INVALID_PARAMETER;
    if (detail::owned_by_kernel(*BaseAddress)) return STATUS_MEMORY_NOT_ALLOCATED;

    if (FreeType == MEM_DECOMMIT) return detail::decommit_pages(address, *RegionSize, BaseAddress, RegionSize);

    xplat_vm_region r{};
    if (!xplat_vm_query(*BaseAddress, &r) || r.state == XPLAT_VM_FREE) return STATUS_MEMORY_NOT_ALLOCATED;
    if (*RegionSize != 0) {
        // NT lets MEM_RELEASE give back part of an allocation, and the game's realloc does that to trim the tail of a
        // large block (xapi__FUN_0014A12E, call at 0x0014A2D6). The host cannot release part of a reservation, so
        // the pages are decommitted instead: they read as zero when committed again, but the address space stays
        // reserved until the whole reservation is released.
        return detail::decommit_pages(address, *RegionSize, BaseAddress, RegionSize);
    }
    // Size 0 releases the whole reservation, so the base must be its start.
    if (r.allocation_base != *BaseAddress) return STATUS_FREE_VM_NOT_AT_BASE;
    const size_t total = detail::reservation_size(*BaseAddress);
    if (!xplat_vm_release(*BaseAddress)) return STATUS_MEMORY_NOT_ALLOCATED;
    *RegionSize = total;
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI NtProtectVirtualMemory(PVOID* BaseAddress, SIZE_T* RegionSize, ULONG NewProtect, ULONG* OldProtect) {
    int prot = 0;
    const NTSTATUS protection = detail::nt_protection("NtProtectVirtualMemory", NewProtect, prot);
    if (protection != STATUS_SUCCESS) return protection;
    if (!detail::in_guest_range(uintptr_t(*BaseAddress), *RegionSize)) return STATUS_INVALID_PARAMETER;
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
    // Like the other Nt*VirtualMemory functions: addresses from 2 GB up are kernel addresses on the Xbox, and the host
    // memory that happens to sit there is not the guest's to look at.
    if (!detail::in_guest_range(uintptr_t(BaseAddress), 1)) return STATUS_INVALID_PARAMETER;
    xplat_vm_region r{};
    if (!xplat_vm_query(BaseAddress, &r)) return STATUS_INVALID_PARAMETER;
    MEMORY_BASIC_INFORMATION& m = *MemoryInformation;
    m.BaseAddress = r.base;
    m.AllocationBase = r.allocation_base;
    // xplat reserves address space as no-access whatever the caller asked for, so this is PAGE_NOACCESS rather than
    // the protection NtAllocateVirtualMemory was called with. No caller in default.xbe reads it (the heap code at
    // 0x00149557 uses BaseAddress, RegionSize and State only).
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
    if (!detail::mm_protection("MmAllocateContiguousMemoryEx", ProtectionType, prot)) return nullptr;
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
    if (!detail::mm_protection("MmAllocateSystemMemory", Protect, prot)) return nullptr;
    return detail::state().pages.allocate(NumberOfBytes, prot);
}

ULONG XBOXAPI MmFreeSystemMemory(PVOID BaseAddress, ULONG /*NumberOfBytes*/) {
    size_t length = 0;
    if (!detail::state().pages.free(BaseAddress, &length)) return 0;
    return ULONG(length / xplat_vm_page_size());   // the number of pages freed
}

void XBOXAPI MmSetAddressProtect(PVOID BaseAddress, ULONG NumberOfBytes, ULONG NewProtect) {
    int prot = 0;
    if (!detail::mm_protection("MmSetAddressProtect", NewProtect, prot)) return;
    // The same range rule as NtProtectVirtualMemory. The kernel's own pool is refused too: it is below 2 GB only
    // because of how the host is built, and on the Xbox it is kernel memory a title cannot reprotect. The pages from
    // MmAllocateContiguousMemory / MmAllocateSystemMemory are allowed: changing their protection is what this
    // function is for.
    if (!detail::in_guest_range(uintptr_t(BaseAddress), NumberOfBytes)) {
        detail::warn_once("MmSetAddressProtect", uint32_t(uintptr_t(BaseAddress)),
                          "the range is not entirely below 2 GB; left as it was");
        return;
    }
    const uint8_t* last_byte = static_cast<const uint8_t*>(BaseAddress) + (NumberOfBytes ? NumberOfBytes - 1 : 0);
    if (detail::state().pool.contains(BaseAddress) || detail::state().pool.contains(last_byte)) {
        detail::warn_once("MmSetAddressProtect", uint32_t(uintptr_t(BaseAddress)),
                          "the range is in the kernel's own pool; left as it was");
        return;
    }
    if (!xplat_vm_protect(BaseAddress, NumberOfBytes, prot, nullptr)) {
        detail::warn_once("MmSetAddressProtect", NewProtect, "could not change the protection; left as it was");
    }
}

ULONG XBOXAPI MmQueryAddressProtect(PVOID VirtualAddress) {
    xplat_vm_region r{};
    if (!xplat_vm_query(VirtualAddress, &r) || r.state != XPLAT_VM_COMMITTED) return 0;
    return detail::to_xbox_prot(r.prot);
}

}  // namespace xkrnl
