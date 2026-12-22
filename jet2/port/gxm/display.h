// What the renderer and the host's vblank thread need of the display (host/device.cpp, through edits.HOST_EDITS).
#pragma once

// Returns at the display's next vertical blank.
extern "C" void jet2_wait_vblank(void);
