// VirtualAlloc, the heap calls and the memory report.
//
// The Vita cannot reserve address space without memory behind it, so a reservation is a
// real allocation: MEM_RESERVE costs what MEM_COMMIT does. The game only ever asks for both together. Commit state and
// protection are bookkeeping only (user memory blocks cannot change protection); writing to a PAGE_READONLY page
// works, where Windows would fault.
#include <jet2_platform.h>
#include <windows.h>

#include <malloc.h>

#include <map>
#include <vector>

#include "arena.h"
#include "os.h"

namespace {

constexpr size_t kPage = 4096;
// Blocks at least this big get their own memory block; smaller ones come from the C heap, so that the few thousand
// memory blocks the kernel allows are not spent on small requests.
constexpr size_t kBlockThreshold = 64 * 1024;

struct Page {
    DWORD protect;
    bool committed;
    bool operator!=(const Page& other) const { return protect != other.protect || committed != other.committed; }
};

struct Allocation {
    size_t bytes;  // whole pages
    DWORD protect;
    bool own_block;
    std::vector<Page> pages;
};

struct Arena {
    jet2::os::Mutex* mutex = jet2::os::mutex_create();
    std::map<uintptr_t, Allocation> blocks;
};

Arena& arena() {
    static Arena* a = new Arena;
    return *a;
}

class ArenaLock {
public:
    ArenaLock() { jet2::os::mutex_lock(arena().mutex); }
    ~ArenaLock() { jet2::os::mutex_unlock(arena().mutex); }
};

using Iterator = std::map<uintptr_t, Allocation>::iterator;

// The allocation holding this address, or end().
Iterator find(uintptr_t address) {
    Iterator next = arena().blocks.upper_bound(address);
    if (next == arena().blocks.begin()) return arena().blocks.end();
    --next;
    return address < next->first + next->second.bytes ? next : arena().blocks.end();
}

size_t round_up(size_t value) { return (value + kPage - 1) & ~(kPage - 1); }

void* fail(DWORD error) {
    SetLastError(error);
    return nullptr;
}

// The pages [address, address + size) of one allocation; false when the range leaves it.
bool page_range(Iterator block, uintptr_t address, size_t size, size_t* first, size_t* last) {
    const uintptr_t offset = address - block->first;
    if (size > block->second.bytes - offset) return false;
    *first = offset / kPage;
    *last = (offset + size + kPage - 1) / kPage;
    return true;
}

void* allocate_new(size_t size, DWORD type, DWORD protect) {
    const size_t bytes = round_up(size);
    const bool own_block = bytes >= kBlockThreshold;
    void* base = own_block ? jet2::os::block_alloc(bytes) : memalign(kPage, bytes);
    if (!base) return fail(ERROR_NOT_ENOUGH_MEMORY);
    if (!own_block) memset(base, 0, bytes);
    Allocation allocation{bytes, protect, own_block,
                          std::vector<Page>(bytes / kPage, Page{protect, (type & MEM_COMMIT) != 0})};
    ArenaLock lock;
    arena().blocks.emplace((uintptr_t)base, std::move(allocation));
    return base;
}

// MEM_COMMIT of pages inside an existing reservation. Decommitted pages were zeroed when they were decommitted.
void* commit(uintptr_t address, size_t size, DWORD protect) {
    ArenaLock lock;
    const Iterator block = find(address);
    size_t first, last;
    if (block == arena().blocks.end() || !page_range(block, address, size, &first, &last))
        return fail(ERROR_INVALID_ADDRESS);
    for (size_t i = first; i < last; ++i) block->second.pages[i] = {protect, true};
    return (void*)(block->first + first * kPage);
}

}  // namespace

extern "C" {

void* KernelVirtualAlloc(void* address, SIZE_T size, DWORD type, DWORD protect) {
    if (size == 0 || !(type & (MEM_COMMIT | MEM_RESERVE))) return fail(ERROR_INVALID_PARAMETER);
    // The Vita has no write watching.
    if (type & MEM_WRITE_WATCH) return fail(ERROR_NOT_SUPPORTED);
    if (!address) return allocate_new(size, type, protect);
    // A given address can only name memory already allocated here: nothing else can be mapped at it.
    if (type & MEM_RESERVE) return fail(ERROR_INVALID_ADDRESS);
    return commit((uintptr_t)address, size, protect);
}

BOOL KernelVirtualFree(void* address, SIZE_T size, DWORD type) {
    const uintptr_t at = (uintptr_t)address;
    ArenaLock lock;
    const Iterator block = find(at);
    if (block == arena().blocks.end()) {
        SetLastError(ERROR_INVALID_ADDRESS);
        return FALSE;
    }
    if (type == MEM_RELEASE) {
        if (size != 0 || at != block->first) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        if (block->second.own_block)
            jet2::os::block_free(address);
        else
            free(address);
        arena().blocks.erase(block);
        return TRUE;
    }
    size_t first, last;
    if (type == MEM_DECOMMIT && size == 0 && at == block->first) size = block->second.bytes;
    if (type != MEM_DECOMMIT || size == 0 || !page_range(block, at, size, &first, &last)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    memset((void*)(block->first + first * kPage), 0, (last - first) * kPage);
    for (size_t i = first; i < last; ++i) block->second.pages[i].committed = false;
    return TRUE;
}

BOOL VirtualProtect(void* address, SIZE_T size, DWORD protect, DWORD* old) {
    if (!old || size == 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    ArenaLock lock;
    const Iterator block = find((uintptr_t)address);
    size_t first, last;
    // The game also protects its own static data and heap blocks: those were and stay read-write.
    if (block == arena().blocks.end() || !page_range(block, (uintptr_t)address, size, &first, &last)) {
        *old = PAGE_READWRITE;
        return TRUE;
    }
    *old = block->second.pages[first].protect;
    for (size_t i = first; i < last; ++i) block->second.pages[i].protect = protect;
    return TRUE;
}

SIZE_T VirtualQuery(const void* address, MEMORY_BASIC_INFORMATION* info, SIZE_T size) {
    if (!info || size < sizeof *info) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    memset(info, 0, sizeof *info);
    const uintptr_t at = (uintptr_t)address & ~(uintptr_t)(kPage - 1);
    info->BaseAddress = (void*)at;
    ArenaLock lock;
    const Iterator block = find(at);
    if (block == arena().blocks.end()) {
        info->State = MEM_FREE;
        info->Protect = PAGE_NOACCESS;
        info->RegionSize = kPage;
        return sizeof *info;
    }
    const std::vector<Page>& pages = block->second.pages;
    const size_t first = (at - block->first) / kPage;
    size_t end = first + 1;
    while (end < pages.size() && !(pages[end] != pages[first])) ++end;
    info->AllocationBase = (void*)block->first;
    info->AllocationProtect = block->second.protect;
    info->RegionSize = (end - first) * kPage;
    info->State = pages[first].committed ? MEM_COMMIT : MEM_RESERVE;
    info->Protect = pages[first].committed ? pages[first].protect : 0;
    info->Type = MEM_PRIVATE;
    return sizeof *info;
}

BOOL IsBadReadPtr(const void* address, UINT_PTR) { return address == nullptr; }

// The process heap is the C library's, so a block may be freed by either side; the game heap (arena.h) is the other.
HANDLE GetProcessHeap(void) { return (HANDLE)(intptr_t)1; }
BOOL HeapDestroy(HANDLE) { return TRUE; }

// Always zeroed, as Jet2's posix layer gives it.
void* KernelHeapAlloc(HANDLE heap, DWORD, SIZE_T size) {
    const size_t bytes = size ? size : 1;
    void* block = heap == jet2::arena_heap() ? jet2::arena_alloc(bytes) : calloc(1, bytes);
    if (!block) SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return block;
}

BOOL KernelHeapFree(HANDLE heap, DWORD, void* block) {
    if (!block) return TRUE;
    if (heap == jet2::arena_heap())
        jet2::arena_free(block);
    else
        free(block);
    return TRUE;
}

void GlobalMemoryStatus(MEMORYSTATUS* status) {
    size_t total = 0, available = 0;
    jet2::os::memory_info(&total, &available);
    available += jet2::arena_free_bytes();
    memset(status, 0, sizeof *status);
    status->dwLength = sizeof *status;
    status->dwTotalPhys = status->dwTotalVirtual = status->dwTotalPageFile = total;
    status->dwAvailPhys = status->dwAvailVirtual = status->dwAvailPageFile = available;
    status->dwMemoryLoad = total ? (DWORD)(100 - available * 100 / total) : 0;
}

void GetSystemInfo(SYSTEM_INFO* info) {
    memset(info, 0, sizeof *info);
    info->dwPageSize = kPage;
    info->dwNumberOfProcessors = jet2::os::cpu_usable(3) ? 4 : 3;
    info->dwActiveProcessorMask = (1u << info->dwNumberOfProcessors) - 1;
    info->dwAllocationGranularity = 64 * 1024;
    info->wProcessorLevel = 9;  // Cortex-A9
}

}  // extern "C"

namespace jet2 {

void log_memory_use() {
    size_t total = 0, least_free = 0;
    os::memory_low(&total, &least_free);
    log_line("memory: at most %u MB of the %u MB of main memory at start were in use, the game's heap has %u MB of them",
             (unsigned)((total - least_free) >> 20), (unsigned)(total >> 20), (unsigned)(arena_reserved() >> 20));
}

}  // namespace jet2
