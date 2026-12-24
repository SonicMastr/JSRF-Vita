// The memory names Jet2's host takes from its own platform file (host/posix/memory.cpp, host/lowmem.cpp on Windows):
// the game heap for crt.cpp, VirtualAlloc for watch.cpp, the image base for log.cpp, and the two calls that keep
// Windows' memory below 4 GB, which mean nothing on a 32-bit system.
#include <windows.h>

#include <jet2_platform.h>

#include "arena.h"

extern "C" {

// Where the program is loaded, for the offsets of the crash log (the linker defines __executable_start).
extern char __executable_start[] __attribute__((weak));
char* g_image = __executable_start;

void HostHoldLow() {}

// A thread's stack is wherever CreateThread puts it.
void HostLowThread(LPTHREAD_START_ROUTINE*, void**) {}

void* HostLowAlloc(void* address, SIZE_T bytes, DWORD type, DWORD protect) {
    // Write watching is not to be had: watch.cpp then compares its own copies.
    if (type & MEM_WRITE_WATCH) return nullptr;
    if (!address) return KernelVirtualAlloc(nullptr, bytes, type, protect);
    // A commit inside what was reserved (which is memory already), recorded when the reservation is the layer's.
    KernelVirtualAlloc(address, bytes, MEM_COMMIT, protect);
    return address;
}

void* HostLowHeapAlloc(SIZE_T bytes, void** heap) {
    *heap = jet2::arena_heap();
    return jet2::arena_alloc(bytes);
}

bool HostOwns(const void* address) { return jet2::arena_owns(address); }

}  // extern "C"

namespace jet2 {

void* alloc_unset(size_t bytes) { return arena_alloc_unset(bytes); }
void free_unset(void* block) { arena_free(block); }

}  // namespace jet2
