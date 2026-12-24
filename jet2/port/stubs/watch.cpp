// Stand-in for host/watch.cpp. Jet2 asks Windows which pages of texture and vertex memory were written
// (MEM_WRITE_WATCH) so that it hashes only those. The Vita has no such thing: the port follows the game's writes
// itself (device/tracker.h), and the edit list asks that instead (device/device_patches.py). So nothing is watched, and
// the watched allocations answer null and false.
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
