#include "budget.h"

// Installed newlib libc.a, lib_a-sbrk.o, _init_vita_heap +0x22..0x30 reads this weak override before main (M15 note).
// Its unmodified 128 MiB default competes with the fully backed 161 MiB guest block.
extern "C" {
unsigned int _newlib_heap_size_user = host::native_host::vita::kHeapBytes;
// Vita runtime link variable, System Internals guide thread startup (M15-D5).
unsigned int sceUserMainThreadStackSize = host::native_host::vita::kMainStackBytes;
}
