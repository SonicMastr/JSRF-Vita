// The display's vertical blank, for the renderer and the host's vblank thread.
#include <psp2/display.h>

#include "display.h"

extern "C" void jet2_wait_vblank(void) { sceDisplayWaitVblankStart(); }
