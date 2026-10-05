// Why this is per-OS: see src/win32/thread_sample.cpp. Not implemented on POSIX yet: the watchdog then logs EIP 0.
#include "xplat/xplat.h"

extern "C" int xplat_thread_sample_pc(uint64_t, uint64_t*) {
    return 0;
}
