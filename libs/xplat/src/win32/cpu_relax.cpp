// xplat_cpu_relax on Windows (xplat.h): YieldProcessor is the Windows SDK's spin-loop hint, the PAUSE instruction on
// x86 and x64. SDL3 has no function for it, so it lives in the OS-specific directory.
#include <windows.h>

#include "xplat/xplat.h"

void xplat_cpu_relax(void) {
    YieldProcessor();
}
