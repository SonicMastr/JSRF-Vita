// Stand-in for host/watch.cpp. Jet2 asks Windows which pages of texture and vertex memory were written
// (MEM_WRITE_WATCH) so that it hashes only those; the Vita has no such thing. So nothing is watched and every answer
// sends the caller to its own fallback:
//   - HostWatchChanged answers -1, and host/textures.cpp:573 hashes the texture each time it is used;
//   - HostWatchGeneration answers 0, and host/device.cpp:3811-3818 hashes the vertex data again for each draw.
// Both are correct and cost CPU: the renderer needs its own dirty tracking.
//
// watch.cpp also held the memory functions the game calls (VirtualAlloc and the heap's, so that the watch saw blocks
// come and go); they are here too, passing on to the platform layer's.
#include <windows.h>

#include <stdlib.h>

// jet2/port/platform (never call VirtualAlloc from here: the game's VirtualAlloc is this file's HostVirtualAlloc).
extern "C" void * KernelVirtualAlloc(void * address, SIZE_T bytes, DWORD type, DWORD protect);
extern "C" BOOL KernelVirtualFree(void * address, SIZE_T bytes, DWORD type);
// src/JSRF/Files/WideFiles.cpp: forgets the wide-file records of a freed block.
void WideBlockFreed(void * block, size_t size);
// host/textures.cpp: a mission's files were loaded.
void HostTextureMission();

// host/device.cpp:148 and host/crt.cpp fall back to ordinary allocations on null and false.
extern "C" void * HostWatchAlloc(size_t) { return nullptr; }
extern "C" bool HostWatchFree(void *) { return false; }
void HostWatchFrame() {}
int HostWatchChanged(const void *, SIZE_T, uint32_t &) { return -1; }
uint32_t HostWatchGeneration(const void *, SIZE_T) { return 0; }

extern "C" void * __stdcall HostVirtualAlloc(void * address, SIZE_T bytes, DWORD type, DWORD protect) {
	return KernelVirtualAlloc(address, bytes, type, protect);
}

extern "C" int __stdcall HostVirtualFree(void * address, SIZE_T bytes, DWORD type) {
	if ((type & MEM_RELEASE) && address) {
		size_t size = 0;
		MEMORY_BASIC_INFORMATION info;
		for (char * p = static_cast<char *>(address);
		     VirtualQuery(p, &info, sizeof info) && info.AllocationBase == address && info.State != MEM_FREE;
		     p += info.RegionSize)
			size += info.RegionSize;
		if (size) WideBlockFreed(address, size);
	}
	return KernelVirtualFree(address, bytes, type);
}

// The game's HeapAlloc and HeapFree (XAPI's heap): zeroed, as Jet2's are.
extern "C" void * __stdcall HostHeapAlloc(void *, unsigned long, SIZE_T bytes) { return calloc(1, bytes); }
extern "C" int __stdcall HostHeapFree(void *, unsigned long, void * block) {
	free(block);
	return TRUE;
}

// Jet2's diagnostics of a mission's lifetime; only the texture cache needs to hear of one (host/textures.cpp).
extern "C" void HostMissionFile(void *, void *, unsigned) { HostTextureMission(); }
extern "C" void HostMissionEnded(void *) {}
extern "C" void HostMissionBuiltFreed(void *) {}
