// Virtual, contiguous and system memory (spec M2 §4.4). Everything comes from the guest arena (spec M4b-D2,
// src/arena.h): one reserved range below 2 GB, handed out first-fit, so a run lays memory out the same way every time.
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

#include <algorithm>
#include <optional>

#include "align.h"
#include "kernel_state.h"
#include "mm_constants.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

// The arena keeps host addresses (spec M14-D2): the host address of guest address `guest`, and back.
uintptr_t host_address(PVOID guest) {
    return uintptr_t(xmem::host<void>(guest));
}

// The range [base, base + size) lies entirely below 2 GB, or entirely inside the arena. Written so that nothing can
// overflow. Guest addresses from 2 GB up are kernel addresses on the Xbox; but where guest addresses are the
// host's own (xmem's base 0 on the PS Vita, spec M28), the arena itself lies above 2 GB, and its addresses are the
// only ones up there the kernel ever hands out.
bool in_guest_range(PVOID base, size_t size) {
    if (base < kGuestAddressLimit && size <= kGuestAddressLimit - base) return true;
    const GuestArena& arena = state().arena;
    const uintptr_t host = host_address(base);
    return host >= arena.base() && host - arena.base() <= arena.size() && size <= arena.size() - (host - arena.base());
}
PVOID guest_address(uintptr_t host) {
    return xmem::guest(reinterpret_cast<const void*>(host));
}
// The guest address of a host pointer that may lie outside guest memory (an OS region next to the image), or 0.
PVOID guest_address_or_zero(const void* host) {
    return host && xmem::guest_fits(host) ? xmem::guest(host) : 0;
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

// Each time the arena's reserved peak passes another 16 MB, one line says how full it is (the arena holds 128 MB in
// jsrf.exe, spec M14-D1; M4b survey §8.1 has the measured peak).
constexpr size_t kArenaReportStep = size_t(16) << 20;
void report_arena_peak(KernelState& k) {
    if (!k.arena.take_peak_step(kArenaReportStep)) return;
    const ArenaStats s = k.arena.stats();
    log(LogLevel::Info, "arena: high water %llu MB reserved, %llu MB committed, largest request %llu KB",
        static_cast<unsigned long long>(s.peak_reserved >> 20), static_cast<unsigned long long>(s.peak_committed >> 20),
        static_cast<unsigned long long>(s.largest_request >> 10));
}

// MEM_DECOMMIT, and MEM_RELEASE of part of a reservation (see NtFreeVirtualMemory): decommits the pages from `address`
// up to `address + size`, or, when size is 0, up to the end of the reservation (NT's meaning of 0). The range must lie
// inside one NtAllocateVirtualMemory reservation. Reports the page-rounded range through the two out parameters.
NTSTATUS decommit_pages(KernelState& k, uintptr_t address, size_t size, PVOID& base_out, SIZE_T& size_out) {
    const std::optional<ArenaBlockInfo> block = k.arena.block_containing(reinterpret_cast<void*>(address));
    if (!block || block->kind != ArenaKind::Virtual) return STATUS_MEMORY_NOT_ALLOCATED;
    const size_t page = kXboxPageBytes;
    const uintptr_t block_end = block->base + block->size;
    const uintptr_t start = round_down(address, page);
    const uintptr_t end = size == 0 ? block_end : round_up(address + size, page);
    if (end > block_end) return STATUS_MEMORY_NOT_ALLOCATED;
    if (!k.arena.decommit(start, end - start, ArenaKind::Virtual)) return STATUS_MEMORY_NOT_ALLOCATED;
    base_out = guest_address(start);
    size_out = SIZE_T(end - start);
    return STATUS_SUCCESS;
}

// MmAllocateContiguousMemory(Ex) and MmAllocateSystemMemory: whole pages, committed, from the arena.
void* allocate_mm(size_t bytes, size_t alignment, int prot) {
    // The upper limit is checked before rounding: rounding a size near 4 GB up to a whole page wraps to 0 in 32 bits.
    if (bytes == 0 || bytes > kGuestAddressLimit) return nullptr;
    KernelState& k = state();
    const size_t length = round_up(bytes, kXboxPageBytes);
    const std::optional<uintptr_t> p = k.arena.reserve(length, alignment, ArenaKind::Mm, prot);
    if (!p) return nullptr;
    if (!k.arena.commit(*p, length, prot, ArenaKind::Mm)) {
        k.arena.release(*p, ArenaKind::Mm);
        return nullptr;
    }
    report_arena_peak(k);
    return reinterpret_cast<void*>(*p);
}

}  // namespace

}  // namespace detail

namespace {

// NtAllocateVirtualMemory's work: `base_address` and `region_size` are the guest's in-out values, written on success.
NTSTATUS allocate_virtual(PVOID& base_address, ULONG_PTR ZeroBits, SIZE_T& region_size, ULONG AllocationType,
                          ULONG Protect) {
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
    if (region_size == 0 || type == 0 || (type & ~(MEM_RESERVE | MEM_COMMIT)) != 0) return STATUS_INVALID_PARAMETER;
    const size_t page = kXboxPageBytes;
    if (!detail::in_guest_range(base_address, region_size)) return STATUS_INVALID_PARAMETER;
    uintptr_t base = base_address ? detail::host_address(base_address) : 0;
    size_t size = region_size;
    // NT treats MEM_COMMIT without a base address as reserve and commit in one go. The game's XAPI heap relies on
    // that for large blocks (xapi__FUN_001497DC, call at 0x00149E4A: BaseAddress NULL, MEM_COMMIT [| MEM_NOZERO]).
    detail::KernelState& k = detail::state();
    if ((type & MEM_RESERVE) != 0 || base == 0) {
        // NT rules: a reservation starts on an allocation-granularity boundary and covers whole pages.
        const uintptr_t start = base ? detail::round_down(base, kXboxGranularity) : 0;
        const size_t length = base ? detail::round_up(base + size, page) - start : detail::round_up(size, page);
        uintptr_t reserved = start;
        if (base) {
            // Amendment A7: an explicit base must name free space in the arena.
            if (!k.arena.reserve_at(start, length, detail::ArenaKind::Virtual, prot)) return STATUS_CONFLICTING_ADDRESSES;
        } else {
            // 64 KB alignment: the Xbox's allocation granularity (spec M4b-D2), on every host (M14-D1).
            const std::optional<uintptr_t> found =
                k.arena.reserve(length, kXboxGranularity, detail::ArenaKind::Virtual, prot);
            if (!found) return STATUS_NO_MEMORY;
            reserved = *found;
        }
        if ((type & MEM_COMMIT) && !k.arena.commit(reserved, length, prot, detail::ArenaKind::Virtual)) {
            k.arena.release(reserved, detail::ArenaKind::Virtual);
            return STATUS_NO_MEMORY;
        }
        detail::report_arena_peak(k);
        base = reserved;
        size = length;
    } else {
        // MEM_COMMIT alone: whole pages inside an existing reservation.
        const uintptr_t start = detail::round_down(base, page);
        const size_t length = detail::round_up(base + size, page) - start;
        if (!k.arena.commit(start, length, prot, detail::ArenaKind::Virtual)) return STATUS_CONFLICTING_ADDRESSES;
        base = start;
        size = length;
    }
    base_address = detail::guest_address(base);
    region_size = SIZE_T(size);
    return STATUS_SUCCESS;
}

// NtFreeVirtualMemory's work, on the guest's in-out values like allocate_virtual.
NTSTATUS free_virtual(PVOID& base_address, SIZE_T& region_size, ULONG FreeType) {
    if (FreeType != MEM_RELEASE && FreeType != MEM_DECOMMIT) return STATUS_INVALID_PARAMETER;
    if (!detail::in_guest_range(base_address, region_size)) return STATUS_INVALID_PARAMETER;
    const uintptr_t address = detail::host_address(base_address);
    detail::KernelState& k = detail::state();
    // Only NtAllocateVirtualMemory reservations (arena blocks of kind Virtual) are freed here. The pool and Mm* memory
    // are other kinds of block, freed by their own functions (ExFreePool, MmFree*); on the Xbox they are above
    // 0x80000000, so NtFreeVirtualMemory refuses them there too.
    const std::optional<detail::ArenaBlockInfo> block = k.arena.block_containing(reinterpret_cast<void*>(address));
    if (!block || block->kind != detail::ArenaKind::Virtual) return STATUS_MEMORY_NOT_ALLOCATED;
    if (FreeType == MEM_DECOMMIT) return detail::decommit_pages(k, address, region_size, base_address, region_size);
    if (region_size != 0) {
        // NT lets MEM_RELEASE give back part of an allocation, and the game's realloc does that to trim the tail of a
        // large block (xapi__FUN_0014A12E, call at 0x0014A2D6). The arena cannot hand out part of a reservation, so
        // the pages are decommitted instead: they read as zero when committed again, but the address space stays
        // reserved until the whole reservation is released.
        return detail::decommit_pages(k, address, region_size, base_address, region_size);
    }
    // Size 0 releases the whole reservation, so the base must be its start.
    if (block->base != address) return STATUS_FREE_VM_NOT_AT_BASE;
    size_t total = 0;
    if (!k.arena.release(block->base, detail::ArenaKind::Virtual, &total)) return STATUS_MEMORY_NOT_ALLOCATED;
    region_size = SIZE_T(total);
    return STATUS_SUCCESS;
}

}  // namespace

NTSTATUS XBOXAPI NtAllocateVirtualMemory(xmem::GuestPtr<PVOID> BaseAddress, ULONG_PTR ZeroBits,
                                         xmem::GuestPtr<SIZE_T> RegionSize, ULONG AllocationType, ULONG Protect) {
    // The guest's variables are copied in and back: the core leaves them as they were on failure.
    PVOID base = *BaseAddress;
    SIZE_T size = *RegionSize;
    const NTSTATUS status = allocate_virtual(base, ZeroBits, size, AllocationType, Protect);
    *BaseAddress = base;
    *RegionSize = size;
    return status;
}

NTSTATUS XBOXAPI NtFreeVirtualMemory(xmem::GuestPtr<PVOID> BaseAddress, xmem::GuestPtr<SIZE_T> RegionSize,
                                     ULONG FreeType) {
    PVOID base = *BaseAddress;
    SIZE_T size = *RegionSize;
    const NTSTATUS status = free_virtual(base, size, FreeType);
    *BaseAddress = base;
    *RegionSize = size;
    return status;
}

NTSTATUS allocate_virtual_memory(xmem::GuestAddr& base, uint32_t zero_bits, uint32_t& size, uint32_t allocation_type,
                                 uint32_t protect) {
    return allocate_virtual(base, zero_bits, size, allocation_type, protect);
}

NTSTATUS free_virtual_memory(xmem::GuestAddr& base, uint32_t& size, uint32_t free_type) {
    return free_virtual(base, size, free_type);
}

NTSTATUS XBOXAPI NtProtectVirtualMemory(xmem::GuestPtr<PVOID> BaseAddress, xmem::GuestPtr<SIZE_T> RegionSize,
                                        ULONG NewProtect, xmem::GuestPtr<ULONG> OldProtect) {
    int prot = 0;
    const NTSTATUS protection = detail::nt_protection("NtProtectVirtualMemory", NewProtect, prot);
    if (protection != STATUS_SUCCESS) return protection;
    if (!detail::in_guest_range(*BaseAddress, *RegionSize)) return STATUS_INVALID_PARAMETER;
    const size_t page = kXboxPageBytes;
    const uintptr_t address = detail::host_address(*BaseAddress);
    const uintptr_t start = detail::round_down(address, page);
    const size_t length = detail::round_up(address + *RegionSize, page) - start;
    detail::KernelState& k = detail::state();
    int old = 0;
    const bool changed = k.arena.contains(reinterpret_cast<void*>(start))
                             ? k.arena.protect(start, length, prot, &old)
                             : xplat_vm_protect(reinterpret_cast<void*>(start), length, prot, &old) != 0;   // the XBE image
    if (!changed) return STATUS_NOT_COMMITTED;
    if (OldProtect) *OldProtect = detail::to_xbox_prot(old);
    *BaseAddress = detail::guest_address(start);
    *RegionSize = SIZE_T(length);
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI NtQueryVirtualMemory(PVOID BaseAddress, xmem::GuestPtr<MEMORY_BASIC_INFORMATION> MemoryInformation) {
    // Like the other Nt*VirtualMemory functions: addresses from 2 GB up are kernel addresses on the Xbox, and the host
    // memory that happens to sit there is not the guest's to look at.
    if (!detail::in_guest_range(BaseAddress, 1)) return STATUS_INVALID_PARAMETER;
    detail::KernelState& k = detail::state();
    const void* const at = xmem::host<const void>(BaseAddress);
    xplat_vm_region r{};
    // Arena addresses answer from the arena's bookkeeping (spec M4b-D2); anything else (the XBE image) from the OS.
    if (k.arena.contains(at)) {
        r = k.arena.query(at);
    } else if (!xplat_vm_query(at, &r)) {
        return STATUS_INVALID_PARAMETER;
    }
    MEMORY_BASIC_INFORMATION& m = *MemoryInformation;
    m.BaseAddress = detail::guest_address_or_zero(r.base);
    m.AllocationBase = detail::guest_address_or_zero(r.allocation_base);
    // Arena reservations report the protection they were made with. (The XBE image, answered by the OS, is not
    // asked about by the game: the heap code at 0x00149557 reads only BaseAddress, RegionSize and State.)
    m.AllocationProtect = r.state == XPLAT_VM_FREE ? 0 : detail::to_xbox_prot(r.allocation_prot);
    m.RegionSize = SIZE_T(r.size);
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
    if (Alignment > kXboxGranularity) {
        detail::warn_once("MmAllocateContiguousMemoryEx", Alignment,
                          "alignment above the allocation granularity is not supported; returning NULL");
        return 0;
    }
    int prot = 0;
    if (!detail::mm_protection("MmAllocateContiguousMemoryEx", ProtectionType, prot)) return 0;
    // Page alignment (spec M4b-D2), or the caller's if larger (amendment A7; at most 64 KB, checked above).
    void* memory = detail::allocate_mm(NumberOfBytes, std::max<size_t>(Alignment, kXboxPageBytes), prot);
    return memory ? xmem::guest(memory) : 0;
}

PVOID XBOXAPI MmAllocateContiguousMemory(ULONG NumberOfBytes) {
    return MmAllocateContiguousMemoryEx(NumberOfBytes, 0, 0xFFFFFFFF, 0, PAGE_READWRITE);
}

void XBOXAPI MmFreeContiguousMemory(PVOID BaseAddress) {
    if (!detail::state().arena.release(detail::host_address(BaseAddress), detail::ArenaKind::Mm)) {
        detail::log(LogLevel::Error, "MmFreeContiguousMemory(0x%08X): not an allocation of ours",
                    unsigned(BaseAddress));
    }
}

ULONG_PTR XBOXAPI MmGetPhysicalAddress(PVOID BaseAddress) {
    return BaseAddress;   // identity: there is no separate physical address space
}

ULONG XBOXAPI MmQueryAllocationSize(PVOID BaseAddress) {
    const uintptr_t address = detail::host_address(BaseAddress);
    const std::optional<detail::ArenaBlockInfo> block =
        detail::state().arena.block_containing(reinterpret_cast<const void*>(address));
    const bool ours = block && block->kind == detail::ArenaKind::Mm && block->base == address;
    return ours ? ULONG(block->size) : 0;
}

uint64_t arena_block_generation() {
    const detail::KernelState* k = detail::state_or_null();
    return k ? k->arena.block_generation() : 0;
}

// The host never pages memory out and does not survive a reboot, so locking pages and keeping contiguous memory
// across a reboot need nothing.
void XBOXAPI MmLockUnlockBufferPages(PVOID, ULONG, BOOLEAN) {}
void XBOXAPI MmLockUnlockPhysicalPage(ULONG_PTR, BOOLEAN) {}
void XBOXAPI MmPersistContiguousMemory(PVOID, ULONG, BOOLEAN) {}

PVOID XBOXAPI MmAllocateSystemMemory(ULONG NumberOfBytes, ULONG Protect) {
    int prot = 0;
    if (!detail::mm_protection("MmAllocateSystemMemory", Protect, prot)) return 0;
    void* memory = detail::allocate_mm(NumberOfBytes, kXboxPageBytes, prot);
    return memory ? xmem::guest(memory) : 0;
}

ULONG XBOXAPI MmFreeSystemMemory(PVOID BaseAddress, ULONG /*NumberOfBytes*/) {
    size_t length = 0;
    if (!detail::state().arena.release(detail::host_address(BaseAddress), detail::ArenaKind::Mm, &length)) return 0;
    return ULONG(length / kXboxPageBytes);   // the number of pages freed
}

void XBOXAPI MmSetAddressProtect(PVOID BaseAddress, ULONG NumberOfBytes, ULONG NewProtect) {
    int prot = 0;
    if (!detail::mm_protection("MmSetAddressProtect", NewProtect, prot)) return;
    // The same range rule as NtProtectVirtualMemory. The kernel's own pool is refused too: it is below 2 GB only
    // because of how the host is built, and on the Xbox it is kernel memory a title cannot reprotect. The pages from
    // MmAllocateContiguousMemory / MmAllocateSystemMemory are allowed: changing their protection is what this
    // function is for.
    if (!detail::in_guest_range(BaseAddress, NumberOfBytes)) {
        detail::warn_once("MmSetAddressProtect", BaseAddress, "the range is not entirely below 2 GB; left as it was");
        return;
    }
    uint8_t* const first_byte = xmem::host<uint8_t>(BaseAddress);
    const uint8_t* last_byte = first_byte + (NumberOfBytes ? NumberOfBytes - 1 : 0);
    if (detail::state().pool.contains(first_byte) || detail::state().pool.contains(last_byte)) {
        detail::warn_once("MmSetAddressProtect", BaseAddress, "the range is in the kernel's own pool; left as it was");
        return;
    }
    detail::KernelState& k = detail::state();
    const bool changed = k.arena.contains(first_byte)
                             ? k.arena.protect(uintptr_t(first_byte), NumberOfBytes, prot, nullptr)
                             : xplat_vm_protect(first_byte, NumberOfBytes, prot, nullptr) != 0;
    if (!changed) detail::warn_once("MmSetAddressProtect", NewProtect, "could not change the protection; left as it was");
}

ULONG XBOXAPI MmQueryAddressProtect(PVOID VirtualAddress) {
    detail::KernelState& k = detail::state();
    const void* const at = xmem::host<const void>(VirtualAddress);
    if (k.arena.contains(at)) {
        const int prot = k.arena.page_protection(at);
        return prot < 0 ? 0 : detail::to_xbox_prot(prot);
    }
    xplat_vm_region r{};
    if (!xplat_vm_query(at, &r) || r.state != XPLAT_VM_COMMITTED) return 0;
    return detail::to_xbox_prot(r.prot);
}

}  // namespace xkrnl
