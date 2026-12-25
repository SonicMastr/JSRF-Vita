// The OS interface on the PS Vita. SDK reference: System Internals Guide, "Kernel" (thread manager: priorities 64
// to 191 where lower is higher, fixed-priority scheduling without time slicing, CPU affinity masks; lightweight
// mutexes; semaphores) and Graphics Internals Guide (sceDisplayWaitVblankStart). Prototypes and constants from the
// VitaSDK headers psp2/kernel/threadmgr/*.h, psp2/kernel/cpu.h, psp2/rtc.h and psp2/display.h.
//
// Link with SceKernelThreadMgr, SceProcessmgr, SceRtc and SceDisplay stubs.
#include <psp2/display.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/rtc.h>

#include <malloc.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <new>

#include "../../../profile/core_load.h"
#include "../os.h"

namespace jet2::os {

// The lightweight mutex: cheaper than a kernel mutex, with its work area in user memory (guide, "Lightweight mutex").
struct Mutex {
    SceKernelLwMutexWork work;
};

struct Signal {
    SceUID semaphore;
};

namespace {

// The longest delay or timeout given to the kernel in one call; longer waits are made of several.
constexpr uint64_t kChunkUs = 60u * 1000 * 1000;

// The guide's SCE_KERNEL_LOWEST_PRIORITY_USER (191); the VitaSDK headers do not define it.
constexpr int kLowestUserPriority = 191;

struct Start {
    void (*entry)(void*);
    void* argument;
};

int thread_main(SceSize size, void* block) {
    if (size != sizeof(Start) || !block) return sceKernelExitDeleteThread(-1);
    const Start start = *static_cast<const Start*>(block);
    start.entry(start.argument);
    return sceKernelExitDeleteThread(0);
}

void civil(const SceDateTime& from, CivilTime& to) {
    to = {from.year,   from.month, from.day, from.hour, from.minute,
          from.second, (int)(from.microsecond / 1000)};
}

}  // namespace

Mutex* mutex_create() {
    Mutex* mutex = new Mutex;
    sceKernelCreateLwMutex(&mutex->work, "jet2 lock", 0, 0, nullptr);
    return mutex;
}
void mutex_destroy(Mutex* mutex) {
    sceKernelDeleteLwMutex(&mutex->work);
    delete mutex;
}
void mutex_lock(Mutex* mutex) { sceKernelLockLwMutex(&mutex->work, 1, nullptr); }
void mutex_unlock(Mutex* mutex) { sceKernelUnlockLwMutex(&mutex->work, 1); }

Signal* signal_create() {
    // Semaphores count against the 2048 kernel synchronisation objects (guide, "Resource limits"); one per thread.
    Signal* signal = new Signal;
    signal->semaphore = sceKernelCreateSema("jet2 park", 0, 0, 0x7fffffff, nullptr);
    return signal;
}

void signal_destroy(Signal* signal) {
    sceKernelDeleteSema(signal->semaphore);
    delete signal;
}

void signal_post(Signal* signal) { sceKernelSignalSema(signal->semaphore, 1); }

bool signal_wait(Signal* signal, uint64_t timeout_us) {
    if (timeout_us == kForever) return sceKernelWaitSema(signal->semaphore, 1, nullptr) >= 0;
    for (;;) {
        const uint64_t part = std::min(timeout_us, kChunkUs);
        SceUInt timeout = (SceUInt)part;
        // Expiry returns SCE_KERNEL_ERROR_WAIT_TIMEOUT (guide, "Synchronization objects").
        if (sceKernelWaitSema(signal->semaphore, 1, &timeout) >= 0) return true;
        if (timeout_us <= part) return false;
        timeout_us -= part;
    }
}

// Microseconds since the process started; it stops while the process is suspended (guide, "Process model").
uint64_t monotonic_us() { return sceKernelGetProcessTimeWide(); }

void sleep_us(uint64_t us) {
    // There is no yield: a 1 us delay gives up the core. (sceKernelDelayThreadCB(0) is rejected on a devkit.)
    if (us == 0) us = 1;
    while (us > 0) {
        const uint64_t part = std::min(us, kChunkUs);
        sceKernelDelayThread((SceUInt)part);
        us -= part;
    }
}

void utc_now(CivilTime& time) {
    SceDateTime now{};
    sceRtcGetCurrentClock(&now, 0);  // time zone 0 minutes: UTC
    civil(now, time);
}

void local_now(CivilTime& time) {
    SceDateTime now{};
    sceRtcGetCurrentClockLocalTime(&now);
    civil(now, time);
}

uint32_t current_thread_id() { return (uint32_t)sceKernelGetThreadId(); }

bool thread_start(void (*entry)(void*), void* argument, const ThreadSpec& spec, uint32_t* id) {
    const SceUID uid = sceKernelCreateThread(spec.name, thread_main, spec.priority, spec.stack_bytes, 0,
                                             (int)spec.cpu_mask, nullptr);
    if (uid < 0) return false;
    if (id) *id = (uint32_t)uid;
    jet2::profile::core_load_thread(uid, spec.name);
    Start start{entry, argument};
    // The argument block is copied to the new thread.
    if (sceKernelStartThread(uid, sizeof start, &start) < 0) {
        sceKernelDeleteThread(uid);
        return false;
    }
    return true;
}

void thread_exit_current() {
    sceKernelExitDeleteThread(0);
    __builtin_unreachable();
}

// Thread id 0 names the calling thread.
void thread_set_priority(uint32_t id, int priority) { sceKernelChangeThreadPriority((SceUID)id, priority); }

void thread_set_cpu_mask(uint32_t id, uint32_t mask) {
    sceKernelChangeThreadCpuAffinityMask((SceUID)id, (int)mask);
}

int thread_cpu_mask(uint32_t id) { return sceKernelGetThreadCpuAffinityMask((SceUID)id); }

bool thread_stack(uint32_t id, uintptr_t* base, size_t* bytes) {
    SceKernelThreadInfo info{};
    info.size = sizeof info;
    if (sceKernelGetThreadInfo((SceUID)id, &info) < 0) return false;
    *base = (uintptr_t)info.stack;
    *bytes = info.stackSize;
    return true;
}

bool cpu_usable(unsigned cpu) {
    if (cpu > 3) return false;
    // A dormant thread bound to the core: creation is refused for a core the process may not use.
    const SceUID probe = sceKernelCreateThread(
        "jet2 cpu probe", [](SceSize, void*) -> int { return 0; }, kLowestUserPriority, 0x1000, 0,
        (int)(SCE_KERNEL_CPU_MASK_USER_0 << cpu), nullptr);
    if (probe < 0) return false;
    sceKernelDeleteThread(probe);
    return true;
}

void wait_vblank() { sceDisplayWaitVblankStart(); }

namespace {

// The least free user memory seen so far (memory_low); no block was allocated before the first look.
std::atomic<size_t> g_least_free{SIZE_MAX};

size_t free_user_memory() {
    SceKernelFreeMemorySizeInfo info{};
    info.size = sizeof info;
    return sceKernelGetFreeMemorySize(&info) >= 0 && info.size_user > 0 ? (size_t)info.size_user : 0;
}

void note_least_free() {
    const size_t now = free_user_memory();
    size_t least = g_least_free.load(std::memory_order_relaxed);
    while (now < least && !g_least_free.compare_exchange_weak(least, now, std::memory_order_relaxed)) {}
}

}  // namespace

// Memory blocks of the ordinary read-write type, sized in 4 KiB pages (Tutorial Internals Guide, "Memory"; at most
// 2048 live blocks, System Internals Guide "Resource limits").
void* block_alloc_unset(size_t bytes) {
    const SceSize size = (SceSize)((bytes + 4095) & ~size_t{4095});
    const SceUID block = sceKernelAllocMemBlock("jet2 memory", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, size, nullptr);
    if (block < 0) return nullptr;
    void* base = nullptr;
    if (sceKernelGetMemBlockBase(block, &base) < 0) {
        sceKernelFreeMemBlock(block);
        return nullptr;
    }
    note_least_free();
    return base;
}

void* block_alloc(size_t bytes) {
    void* base = block_alloc_unset(bytes);
    if (base) std::memset(base, 0, (bytes + 4095) & ~size_t{4095});
    return base;
}

void block_free(void* base) {
    const SceUID block = sceKernelFindMemBlockByAddr(base, 0);
    if (block >= 0) sceKernelFreeMemBlock(block);
}

void memory_info(size_t* total, size_t* available) {
    const size_t free_blocks = free_user_memory();
    // The C heap was taken from the user budget as one block at start; what is free inside it is available too.
    const struct mallinfo heap = mallinfo();
    *available = free_blocks + (size_t)heap.fordblks;
    static const size_t at_start = free_blocks + (size_t)heap.arena;
    *total = at_start;
}

void memory_low(size_t* total, size_t* least_free) {
    size_t available = 0;
    memory_info(total, &available);
    note_least_free();
    *least_free = g_least_free.load(std::memory_order_relaxed);
}

namespace {

// Created on first use, without allocating: malloc is wrapped onto the heap this lock guards.
SceKernelLwMutexWork g_arena_work;
// Explicitly aligned, so that the atomics stay instructions under -fmax-type-align=1 (windows.h).
typedef int __attribute__((aligned(4))) Word;
Word g_arena_state;  // 0 none, 1 being made, 2 ready
constexpr unsigned kArenaLockTries = 32;   // about 5 us in all at 444 MHz
constexpr unsigned kArenaLockPause = 40;   // instructions between two

}  // namespace

void arena_lock() {
    while (__atomic_load_n(&g_arena_state, __ATOMIC_ACQUIRE) != 2) {
        int none = 0;
        if (__atomic_compare_exchange_n(&g_arena_state, &none, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            sceKernelCreateLwMutex(&g_arena_work, "jet2 heap", 0, 0, nullptr);
            __atomic_store_n(&g_arena_state, 2, __ATOMIC_RELEASE);
        } else {
            sceKernelDelayThread(100);
        }
    }
    // The holder is most often on another core and lets go within a few microseconds; to sleep and be woken takes about
    // thirty. So it is tried for a few first, and the wait is for a holder that has lost its core.
    for (unsigned tries = 0; tries < kArenaLockTries; ++tries) {
        if (sceKernelTryLockLwMutex(&g_arena_work, 1) >= 0) return;
        for (unsigned i = 0; i < kArenaLockPause; ++i) __asm__ volatile("nop");
    }
    sceKernelLockLwMutex(&g_arena_work, 1, nullptr);
}

void arena_unlock() { sceKernelUnlockLwMutex(&g_arena_work, 1); }

// SceLibKernel's dlmalloc heaps over memory the program gives them (VitaSDK psp2/kernel/clib.h; not in Sony's SDK
// reference).
void* mspace_create(void* base, size_t bytes) { return sceClibMspaceCreate(base, (SceSize)bytes); }
void* mspace_alloc(void* space, size_t bytes) { return sceClibMspaceMemalign(space, 16, (SceSize)bytes); }
size_t mspace_usable(void*, void* block) { return sceClibMspaceMallocUsableSize(block); }
void mspace_free(void* space, void* block) { sceClibMspaceFree(space, block); }

uint64_t thread_cpu_us(uint32_t id) {
    SceKernelThreadInfo info{};
    info.size = sizeof info;
    if (sceKernelGetThreadInfo((SceUID)id, &info) < 0) return 0;
    return (uint64_t)info.runClocks;
}

void process_exit(int code) {
    sceKernelExitProcess(code);
    __builtin_unreachable();
}

}  // namespace jet2::os
