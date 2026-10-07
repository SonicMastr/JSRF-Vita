// Why this is per-OS: SDL3 has no virtual-memory API. On Linux (and other POSIX hosts) this maps xplat_vm_* onto mmap,
// mprotect and madvise, with the page states recorded in a VmBook (common/vm_book.h) so that xplat_vm_query answers as
// VirtualQuery does: POSIX has no call that describes a mapping's reserved and committed pages.
//   - reserve: an anonymous PROT_NONE mapping (MAP_NORESERVE: no swap is set aside), aligned to xplat_vm_granularity()
//     like NT's reservations by mapping a little more and trimming both ends;
//   - commit: mprotect to the protection; pages that were not committed read as zero, as a fresh anonymous mapping
//     does, and decommit makes sure of it for pages committed before (below);
//   - decommit: madvise(MADV_DONTNEED), which on a private anonymous mapping drops the pages so they read as zero
//     again, then PROT_NONE;
//   - below_2gb: MAP_32BIT on x86-64 (the low 2 GB), otherwise a search with MAP_FIXED_NOREPLACE hints below 2 GB.
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include "common/vm_book.h"
#include "xplat/xplat.h"

namespace {

// NT's allocation granularity, kept so that reservations line up the same way on every host (the kernel's arena
// asks for 64 KB alignment where the guest can see it, spec M14-D1).
constexpr size_t kGranularity = 0x10000;
constexpr uintptr_t k2GB = 0x80000000u;

size_t page_size() {
    static const size_t size = size_t(sysconf(_SC_PAGESIZE));
    return size;
}

std::mutex g_lock;   // guards the book and the reservation sizes
xplat::VmBook& book() {
    static xplat::VmBook b(page_size());
    return b;
}
std::map<uintptr_t, size_t> g_sizes;   // reservation base -> mapped bytes

int to_posix(int prot) {
    int p = PROT_NONE;
    if (prot & XPLAT_VM_READ) p |= PROT_READ;
    if (prot & XPLAT_VM_WRITE) p |= PROT_READ | PROT_WRITE;   // as on Windows, write implies read
    if (prot & XPLAT_VM_EXEC) p |= PROT_EXEC;
    return p;
}

size_t round_up(size_t value, size_t to) {
    return (value + to - 1) / to * to;
}

// Maps `size` bytes (a multiple of kGranularity) at a kGranularity-aligned address: maps size + kGranularity at
// `hint` with `flags` and unmaps what lies before the first aligned address and after the block.
void* map_aligned(void* hint, size_t size, int flags) {
    const size_t mapped = size + kGranularity;
    void* raw = mmap(hint, mapped, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | flags, -1, 0);
    if (raw == MAP_FAILED) return nullptr;
    const uintptr_t start = uintptr_t(raw);
    const uintptr_t aligned = round_up(start, kGranularity);
    if (aligned > start) munmap(raw, aligned - start);
    const uintptr_t end = start + mapped;
    if (end > aligned + size) munmap(reinterpret_cast<void*>(aligned + size), end - (aligned + size));
    return reinterpret_cast<void*>(aligned);
}

void* reserve_below_2gb(size_t size) {
#if defined(MAP_32BIT)
    if (void* p = map_aligned(nullptr, size, MAP_32BIT)) {
        if (uintptr_t(p) + size <= k2GB) return p;
        munmap(p, size);
    }
#endif
#if defined(MAP_FIXED_NOREPLACE)
    // Hints from 256 MB up, a granule apart: MAP_FIXED_NOREPLACE fails rather than move when the range is taken.
    for (uintptr_t hint = 0x10000000; hint + size <= k2GB; hint += 0x1000000) {
        void* p = mmap(reinterpret_cast<void*>(hint), size, PROT_NONE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
        if (p != MAP_FAILED) return p;
    }
#endif
    return nullptr;
}

void* record(void* base, size_t size) {
    if (!base) return nullptr;
    std::lock_guard<std::mutex> guard(g_lock);
    book().add(uintptr_t(base), size, XPLAT_VM_NOACCESS);
    g_sizes[uintptr_t(base)] = size;
    return base;
}

}  // namespace

extern "C" void* xplat_vm_reserve(void* address, size_t size, int below_2gb) {
    if (size == 0) return nullptr;
    const size_t bytes = round_up(size, kGranularity);
    if (address) {
        // NT rounds the address down to the granularity and reserves exactly there, or fails.
        const uintptr_t start = uintptr_t(address) / kGranularity * kGranularity;
        if (below_2gb && (start >= k2GB || bytes > k2GB - start)) return nullptr;
        return xplat_vm_reserve_fixed(reinterpret_cast<void*>(start), bytes);
    }
    return record(below_2gb ? reserve_below_2gb(bytes) : map_aligned(nullptr, bytes, 0), bytes);
}

extern "C" void* xplat_vm_reserve_fixed(void* address, size_t size) {
    if (!address || uintptr_t(address) % kGranularity != 0 || size == 0) return nullptr;
    const size_t bytes = round_up(size, kGranularity);
#if defined(MAP_FIXED_NOREPLACE)
    void* p = mmap(address, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) return nullptr;
    if (p != address) {   // a kernel older than 4.17 ignores the flag and may place the mapping elsewhere
        munmap(p, bytes);
        return nullptr;
    }
    return record(p, bytes);
#else
    void* p = mmap(address, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return nullptr;
    if (p != address) {
        munmap(p, bytes);
        return nullptr;
    }
    return record(p, bytes);
#endif
}

extern "C" int xplat_vm_commit(void* address, size_t size, int prot) {
    std::vector<xplat::VmRange> fresh;
    std::lock_guard<std::mutex> guard(g_lock);
    if (!book().commit(uintptr_t(address), size, prot, &fresh)) return 0;
    // The book rounded the range to pages; so does mprotect, given a page-aligned start.
    const uintptr_t first = uintptr_t(address) / page_size() * page_size();
    const size_t length = round_up(uintptr_t(address) + size - first, page_size());
    return mprotect(reinterpret_cast<void*>(first), length, to_posix(prot)) == 0 ? 1 : 0;
}

extern "C" int xplat_vm_decommit(void* address, size_t size) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (!book().decommit(uintptr_t(address), size)) return 0;
    const uintptr_t first = uintptr_t(address) / page_size() * page_size();
    const size_t length = round_up(uintptr_t(address) + size - first, page_size());
    void* const at = reinterpret_cast<void*>(first);
    // Dropped pages of a private anonymous mapping read as zero when committed again.
    if (madvise(at, length, MADV_DONTNEED) != 0) return 0;
    return mprotect(at, length, PROT_NONE) == 0 ? 1 : 0;
}

extern "C" int xplat_vm_release(void* address) {
    std::lock_guard<std::mutex> guard(g_lock);
    const auto it = g_sizes.find(uintptr_t(address));
    if (it == g_sizes.end()) return 0;
    size_t size = 0;
    book().remove(it->first, &size);
    const int unmapped = munmap(address, it->second);
    g_sizes.erase(it);
    return unmapped == 0 ? 1 : 0;
}

extern "C" int xplat_vm_protect(void* address, size_t size, int prot, int* old_prot) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (!book().protect(uintptr_t(address), size, prot, old_prot)) return 0;
    const uintptr_t first = uintptr_t(address) / page_size() * page_size();
    const size_t length = round_up(uintptr_t(address) + size - first, page_size());
    return mprotect(reinterpret_cast<void*>(first), length, to_posix(prot)) == 0 ? 1 : 0;
}

extern "C" int xplat_vm_query(const void* address, xplat_vm_region* out) {
    std::lock_guard<std::mutex> guard(g_lock);
    return book().query(uintptr_t(address), out) ? 1 : 0;
}

extern "C" size_t xplat_vm_page_size(void) {
    return page_size();
}

extern "C" size_t xplat_vm_granularity(void) {
    return kGranularity;
}
