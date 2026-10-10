#include "budget.h"
#include <psp2/kernel/sysmem.h>
#include "log.h"

namespace host::native_host::vita {
void log_free_memory(const char* phase) {
    SceKernelFreeMemorySizeInfo info{};
    info.size = sizeof info;
    const int result = sceKernelGetFreeMemorySize(&info);
    if (result < 0) {
        log::write(log::Level::Warn, "Vita memory %s: query failed 0x%08X", phase, unsigned(result));
        return;
    }
    // Installed psp2/kernel/sysmem.h: free bytes for USER_RW, CDRAM_RW and MAIN_PHYCONT_*_RW blocks (M15-D4).
    log::write(log::Level::Info, "Vita memory %s: free user %d, CDRAM %d, contiguous %d bytes",
               phase, info.size_user, info.size_cdram, info.size_phycont);
}
}  // namespace host::native_host::vita

// Installed newlib libc.a, lib_a-sbrk.o, _init_vita_heap +0x22..0x30 reads this weak override before main (M15 note).
// Its unmodified 128 MiB default competes with the fully backed 161 MiB guest block.
extern "C" {
unsigned int _newlib_heap_size_user = host::native_host::vita::kHeapBytes;
// Vita runtime link variable, System Internals guide thread startup (M15-D5).
unsigned int sceUserMainThreadStackSize = host::native_host::vita::kMainStackBytes;
}
