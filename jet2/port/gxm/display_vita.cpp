// The display's vertical blank, for the renderer and the host's vblank thread.
#include <jet2_platform.h>
#include <psp2/display.h>

#include "display.h"

extern "C" void jet2_wait_vblank(void) {
	jet2::trace_call("wait for the vertical blank", __builtin_return_address(0));
	sceDisplayWaitVblankStart();
}
