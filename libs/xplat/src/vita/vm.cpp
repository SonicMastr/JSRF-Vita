// Why this is per-OS: SDL3 has no virtual-memory API. The PS Vita cannot reserve address space without memory behind
// it: sceKernelAllocMemBlock returns a block backed from the start, and a user process cannot change the protection of
// its pages. So here (spec M13 §3, M15):
//   - xplat_vm_reserve allocates the whole block (USER_RW, in 4 KB pages) and records it in a VmBook
//     (common/vm_book.h); commit, decommit and protect change only the book, which xplat_vm_query reads;
//   - committing pages that were not committed clears them, because committed memory reads as zero;
//   - protection is recorded but not enforced: a write to a read-only page is not caught;
//   - an address cannot be chosen: xplat_vm_reserve with an address, and xplat_vm_reserve_fixed, fail. So does
//     below_2gb, unless the block happens to lie below 0x80000000 (Vita user blocks normally lie above it). The
//     recompiled game reaches guest memory through xmem's base pointer instead (spec M13-D3, M14);
//   - a reservation uses real memory at once, so reserving more than the game needs exhausts the Vita's RAM.
#include <psp2/kernel/sysmem.h>

#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include "common/vm_book.h"
#include "xplat/xplat.h"

namespace {

// The Vita's page size, and the size unit of a USER_RW memory block (vitasdk psp2/kernel/sysmem.h).
constexpr size_t kPageSize = 4096;
constexpr uintptr_t k2GB = 0x80000000u;

std::mutex g_lock;   // guards the book and the block ids
xplat::VmBook g_book(kPageSize);
std::map<uintptr_t, SceUID> g_blocks;   // reservation base -> the memory block behind it

size_t round_up_to_pages(size_t size) {
    return (size + kPageSize - 1) / kPageSize * kPageSize;
}

}  // namespace

extern "C" void* xplat_vm_reserve(void* address, size_t size, int below_2gb) {
    if (address || size == 0) return nullptr;   // the Vita places blocks itself
    const size_t bytes = round_up_to_pages(size);
    const SceUID block = sceKernelAllocMemBlock("xplat_vm", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, bytes, nullptr);
    if (block < 0) return nullptr;
    void* base = nullptr;
    if (sceKernelGetMemBlockBase(block, &base) < 0 ||
        (below_2gb && (uintptr_t(base) >= k2GB || bytes > k2GB - uintptr_t(base)))) {
        sceKernelFreeMemBlock(block);
        return nullptr;
    }
    std::lock_guard<std::mutex> guard(g_lock);
    g_book.add(uintptr_t(base), bytes, XPLAT_VM_NOACCESS);
    g_blocks[uintptr_t(base)] = block;
    return base;
}

extern "C" void* xplat_vm_reserve_fixed(void*, size_t) {
    return nullptr;   // no address can be chosen on the Vita (see the top of this file)
}

extern "C" int xplat_vm_commit(void* address, size_t size, int prot) {
    std::vector<xplat::VmRange> fresh;
    std::lock_guard<std::mutex> guard(g_lock);
    if (!g_book.commit(uintptr_t(address), size, prot, &fresh)) return 0;
    for (const xplat::VmRange& range : fresh) std::memset(reinterpret_cast<void*>(range.base), 0, range.size);
    return 1;
}

extern "C" int xplat_vm_decommit(void* address, size_t size) {
    std::lock_guard<std::mutex> guard(g_lock);
    return g_book.decommit(uintptr_t(address), size) ? 1 : 0;
}

extern "C" int xplat_vm_release(void* address) {
    std::lock_guard<std::mutex> guard(g_lock);
    const auto it = g_blocks.find(uintptr_t(address));
    if (it == g_blocks.end()) return 0;
    size_t size = 0;
    g_book.remove(it->first, &size);
    const int freed = sceKernelFreeMemBlock(it->second);
    g_blocks.erase(it);
    return freed >= 0 ? 1 : 0;
}

extern "C" int xplat_vm_protect(void* address, size_t size, int prot, int* old_prot) {
    std::lock_guard<std::mutex> guard(g_lock);
    return g_book.protect(uintptr_t(address), size, prot, old_prot) ? 1 : 0;
}

extern "C" int xplat_vm_query(const void* address, xplat_vm_region* out) {
    std::lock_guard<std::mutex> guard(g_lock);
    return g_book.query(uintptr_t(address), out) ? 1 : 0;
}

extern "C" size_t xplat_vm_page_size(void) {
    return kPageSize;
}

extern "C" size_t xplat_vm_granularity(void) {
    return kPageSize;   // a block can start at any page
}
