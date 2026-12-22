// Calls whose arguments the game's units and the platform's lay out differently, which the linker cannot see for C
// names (build/abi_check.py finds them). link.py renames the game's references to these.
#include <windows.h>

// The game's structures are packed to four, so its LARGE_INTEGER passed by value takes the next two argument registers;
// the platform's, aligned to eight, takes the next even pair (the ARM calling convention, AAPCS 6.4).
extern "C" BOOL jet2_game_SetFilePointerEx(HANDLE file, DWORD low, LONG high, LARGE_INTEGER * position, DWORD method) {
	LARGE_INTEGER distance;
	distance.LowPart = low;
	distance.HighPart = high;
	return SetFilePointerEx(file, distance, position, method);
}
