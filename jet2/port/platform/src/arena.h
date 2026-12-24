// The game's heap. Jet2's crt.cpp replaces malloc and free (--wrap) and takes its blocks from HostLowHeapAlloc; it
// must tell them from the C library's own blocks (HostOwns), so they live in memory of this heap only. Nothing here
// may call malloc or new: that would come back here.
#pragma once

#include <windows.h>

namespace jet2 {

void* arena_alloc(size_t bytes);  // zeroed, 16-byte aligned; nullptr when out of memory
// The same block as it is, for data that is written whole at once: zeroing a large block takes half as long as copying
// into it.
void* arena_alloc_unset(size_t bytes);
void arena_free(void* block);
bool arena_owns(const void* address);
// The heap handle HostLowHeapAlloc gives (HeapFree takes it back).
HANDLE arena_heap();
// Bytes taken from the system, and those of them that are free.
size_t arena_reserved();
size_t arena_free_bytes();

}  // namespace jet2
