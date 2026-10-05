// Why this is per-OS: SDL3 has no virtual-memory API. This maps xplat_vm_* onto VirtualAlloc and friends.
#include <windows.h>

#include <algorithm>
#include <atomic>

#include "xplat/xplat.h"

namespace {

// Where the next below-2 GB search starts (see reserve_below_2gb). Threads racing on it can aim at the same gap; the
// loser of that race recovers in reserve_in_range, so the hint only decides where a search begins.
std::atomic<uintptr_t> g_next_search_start{0};

// The highest address below_2gb reservations may reach (spec M2 §4.4: guest-visible memory stays below 2 GB).
constexpr uintptr_t k2GB = 0x80000000u;

DWORD to_win32(int prot) {
    const bool r = prot & XPLAT_VM_READ, w = prot & XPLAT_VM_WRITE, x = prot & XPLAT_VM_EXEC;
    // Windows has no write-only pages, so write implies read.
    if (x) return w ? PAGE_EXECUTE_READWRITE : (r ? PAGE_EXECUTE_READ : PAGE_EXECUTE);
    if (w) return PAGE_READWRITE;
    if (r) return PAGE_READONLY;
    return PAGE_NOACCESS;
}

int from_win32(DWORD p) {
    switch (p & 0xFF) {   // the low byte is the access; higher bits are modifiers like PAGE_GUARD
        case PAGE_READONLY: return XPLAT_VM_READ;
        case PAGE_READWRITE:
        case PAGE_WRITECOPY: return XPLAT_VM_READ | XPLAT_VM_WRITE;
        case PAGE_EXECUTE: return XPLAT_VM_EXEC;
        case PAGE_EXECUTE_READ: return XPLAT_VM_READ | XPLAT_VM_EXEC;
        case PAGE_EXECUTE_READWRITE:
        case PAGE_EXECUTE_WRITECOPY: return XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC;
        default: return XPLAT_VM_NOACCESS;
    }
}

SYSTEM_INFO system_info() {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si;
}

uintptr_t align_up(uintptr_t v, uintptr_t a) {
    return (v + a - 1) / a * a;
}

// Searches [first, last) one VirtualQuery region at a time for a free gap that fits `size` and reserves it. Another
// thread can take the gap between our VirtualQuery and our VirtualAlloc. Then `region_end` is stale (the winner's
// block now sits inside that free region), so jumping to it would skip the rest of a large free region and could
// report out-of-memory with space left. After a lost race the walk continues one granule further instead, where the
// next VirtualQuery sees the winner's block and the free space behind it.
void* reserve_in_range(uintptr_t first, uintptr_t last, size_t size, uintptr_t granularity) {
    uintptr_t p = first;
    while (p < last && size <= last - p) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof mbi) == 0) break;
        const uintptr_t region_end = uintptr_t(mbi.BaseAddress) + mbi.RegionSize;
        if (mbi.State == MEM_FREE) {
            const uintptr_t start = align_up(p, granularity);
            if (start + size <= region_end && start + size <= last) {
                void* r = VirtualAlloc(reinterpret_cast<void*>(start), size, MEM_RESERVE, PAGE_NOACCESS);
                if (r) {
                    g_next_search_start = start + size;   // the next search starts behind this block
                    return r;
                }
                p = start + granularity;   // lost the race: look again right here, not at the stale region_end
                continue;
            }
        }
        p = region_end;
    }
    return nullptr;
}

// Next-fit: the search starts where the previous reservation ended and wraps to the bottom once. The game reserves
// thousands of small blocks (each takes a whole allocation-granularity slot); restarting at the bottom every time
// walked every earlier block, so n calls cost n^2/2 VirtualQuery calls (2400 calls took 17 s, tests/xplat
// "many small reservations below 2 GB stay fast"). Gaps freed behind the cursor are found again after the wrap. The
// second pass stops at `cursor + size`, not at `cursor`: a gap that straddles the cursor starts below it and ends
// above it, and only a bound of cursor + size lets a block of this size start in the part below.
void* reserve_below_2gb(size_t size) {
    const SYSTEM_INFO si = system_info();
    const uintptr_t granularity = si.dwAllocationGranularity;
    const uintptr_t lowest = uintptr_t(si.lpMinimumApplicationAddress);
    const uintptr_t cursor = std::max(g_next_search_start.load(), lowest);
    if (void* r = reserve_in_range(cursor, k2GB, size, granularity)) return r;
    return reserve_in_range(lowest, std::min(cursor + size, k2GB), size, granularity);
}

}  // namespace

extern "C" void* xplat_vm_reserve(void* address, size_t size, int below_2gb) {
    if (address) {
        if (below_2gb && (uintptr_t(address) >= k2GB || size > k2GB - uintptr_t(address))) return nullptr;
        return VirtualAlloc(address, size, MEM_RESERVE, PAGE_NOACCESS);
    }
    if (below_2gb) return reserve_below_2gb(size);
    return VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS);
}

extern "C" void* xplat_vm_reserve_fixed(void* address, size_t size) {
    // VirtualAlloc would round an unaligned address down to the granularity; a fixed reservation must start exactly
    // where it was asked to, so an unaligned one is refused instead. (The `r != address` test below would catch a
    // rounded-down result too; refusing first keeps the call from touching the address space at all.)
    if (!address || uintptr_t(address) % system_info().dwAllocationGranularity != 0) return nullptr;
    void* r = VirtualAlloc(address, size, MEM_RESERVE, PAGE_NOACCESS);
    if (r && r != address) {
        VirtualFree(r, 0, MEM_RELEASE);
        return nullptr;
    }
    return r;
}

extern "C" int xplat_vm_commit(void* address, size_t size, int prot) {
    return VirtualAlloc(address, size, MEM_COMMIT, to_win32(prot)) ? 1 : 0;
}

extern "C" int xplat_vm_decommit(void* address, size_t size) {
    return VirtualFree(address, size, MEM_DECOMMIT) ? 1 : 0;
}

extern "C" int xplat_vm_release(void* address) {
    return VirtualFree(address, 0, MEM_RELEASE) ? 1 : 0;
}

extern "C" int xplat_vm_protect(void* address, size_t size, int prot, int* old_prot) {
    DWORD old = 0;
    if (!VirtualProtect(address, size, to_win32(prot), &old)) return 0;
    if (old_prot) *old_prot = from_win32(old);
    return 1;
}

extern "C" int xplat_vm_query(const void* address, xplat_vm_region* out) {
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(address, &mbi, sizeof mbi) == 0) return 0;
    out->base = mbi.BaseAddress;
    out->allocation_base = mbi.State == MEM_FREE ? nullptr : mbi.AllocationBase;
    out->size = mbi.RegionSize;
    out->state = mbi.State == MEM_COMMIT ? XPLAT_VM_COMMITTED : mbi.State == MEM_RESERVE ? XPLAT_VM_RESERVED : XPLAT_VM_FREE;
    out->prot = mbi.State == MEM_COMMIT ? from_win32(mbi.Protect) : XPLAT_VM_NOACCESS;
    out->allocation_prot = mbi.State == MEM_FREE ? XPLAT_VM_NOACCESS : from_win32(mbi.AllocationProtect);
    return 1;
}

extern "C" size_t xplat_vm_page_size(void) {
    return system_info().dwPageSize;
}

extern "C" size_t xplat_vm_granularity(void) {
    return system_info().dwAllocationGranularity;
}
