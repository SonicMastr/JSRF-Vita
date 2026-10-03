// Timed waits on POSIX systems are not tick-limited, so there is nothing to request (xplat.h).
#include "xplat/xplat.h"

extern "C" void xplat_request_precise_timers(void) {}
