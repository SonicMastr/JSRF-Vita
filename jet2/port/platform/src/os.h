// The platform layer's one view of the operating system. Everything above it (handles, waits, threads, memory, files)
// is portable logic; src/vita/os_vita.cpp implements this with sceKernel*/sceIo*, src/pc/os_std.cpp with the C++
// library for the tests on a PC.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace jet2::os {

constexpr uint64_t kForever = UINT64_MAX;

// A plain, non-recursive mutex.
struct Mutex;
Mutex* mutex_create();
void mutex_destroy(Mutex* mutex);  // nobody holds it or waits for it
void mutex_lock(Mutex* mutex);
void mutex_unlock(Mutex* mutex);

// A counting semaphore: each thread sleeps on its own one (its "park").
struct Signal;
Signal* signal_create();
void signal_destroy(Signal* signal);
void signal_post(Signal* signal);
// Takes one count, waiting at most timeout_us (kForever: no limit). False when the time ran out.
bool signal_wait(Signal* signal, uint64_t timeout_us);

uint64_t monotonic_us();
// Blocks for at least us microseconds; 0 gives up the core to any other ready thread.
void sleep_us(uint64_t us);

struct CivilTime {
    int year, month, day, hour, minute, second, millisecond;
};
void utc_now(CivilTime& time);
void local_now(CivilTime& time);

uint32_t current_thread_id();

struct ThreadSpec {
    const char* name;
    int priority;       // Vita numbering: 64 (highest) to 191
    uint32_t cpu_mask;  // SCE_KERNEL_CPU_MASK_*; 0: every core the process may use
    size_t stack_bytes;
};
// Starts a detached thread. Returns false when the system refuses; *id gets its thread id.
bool thread_start(void (*entry)(void*), void* argument, const ThreadSpec& spec, uint32_t* id);
// Ends the calling thread (started by thread_start) from inside it.
[[noreturn]] void thread_exit_current();
// id 0: the calling thread.
void thread_set_priority(uint32_t id, int priority);
void thread_set_cpu_mask(uint32_t id, uint32_t mask);
// The cores the system says the thread may run on; negative when it does not say.
int thread_cpu_mask(uint32_t id);
// The thread's stack; false when the system does not say.
bool thread_stack(uint32_t id, uintptr_t* base, size_t* bytes);
// Can a thread be bound to this core? (Core 3 needs CapUnlocker.)
bool cpu_usable(unsigned cpu);

// Blocks until the display's next vertical blank.
void wait_vblank();

// Page-aligned (4 KiB) zeroed memory straight from the system, for large blocks. nullptr when there is none.
void* block_alloc(size_t bytes);
// The same memory as it is, not cleared: for a block that is written whole at once.
void* block_alloc_unset(size_t bytes);
void block_free(void* base);
// User memory in all (as at start) and still free.
void memory_info(size_t* total, size_t* available);
// User memory in all, and the least of it that was ever free: right after a block_alloc, or now.
void memory_low(size_t* total, size_t* least_free);

// The lock of the game's heap (arena.cpp). Its storage is static: the heap is used before and by every allocator.
void arena_lock();
void arena_unlock();
// A heap of its own inside [base, base + bytes); calls are made with arena_lock held.
void* mspace_create(void* base, size_t bytes);
void* mspace_alloc(void* space, size_t bytes);  // 16-byte aligned; nullptr when there is no room
size_t mspace_usable(void* space, void* block);  // the bytes the block takes
void mspace_free(void* space, void* block);

// CPU time a thread has had, in microseconds.
uint64_t thread_cpu_us(uint32_t id);

[[noreturn]] void process_exit(int code);

}  // namespace jet2::os
