// A stand-in for the vertical blank until the platform layer provides one: it paces to the Vita's 59.94 Hz by the
// process clock, without following the display's phase.
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "display.h"

extern "C" __attribute__((weak)) void jet2_wait_vblank(void) {
	constexpr unsigned long long PERIOD = 16683;   // microseconds, 1/59.94 s
	const unsigned long long now = sceKernelGetProcessTimeWide();
	sceKernelDelayThread(static_cast<SceUInt>(PERIOD - now % PERIOD));
}
