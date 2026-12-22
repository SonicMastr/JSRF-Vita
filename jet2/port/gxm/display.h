// What the renderer and the host's vblank thread need of the display (host/device.cpp, through edits.HOST_EDITS).
#pragma once

// Returns at the display's next vertical blank. display_stand_in.cpp has a weak version that only sleeps to the next
// multiple of the refresh period; the platform layer's strong one, waiting for the real blank, replaces it.
extern "C" void jet2_wait_vblank(void);
