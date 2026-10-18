// The thread census's statistics on a desktop (spec M18-D1): none. The census is a PS Vita measurement
// (--thread-census is refused on a PC build); SDL3 has no API for a thread's run time or a CPU's idle time, and a
// desktop's numbers would not be the device's anyway. The Vita's are in src/vita/census.cpp.
#include "xplat/xplat.h"

extern "C" int xplat_thread_stats_of(uint64_t, xplat_thread_stats*) {
    return 0;
}

extern "C" int xplat_read_cpu_stats(xplat_cpu_stats*, int) {
    return 0;
}
