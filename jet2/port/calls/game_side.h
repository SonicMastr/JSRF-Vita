// What the engine reads of the game. The game thread's: the state arrays the game writes itself (spec M30-D4), the
// index data it reads right after SetIndices, and the action being drawn (spec M30-D6).
#pragma once

#include <stdint.h>

extern "C" {

extern uint32_t D3D__RenderState[146];
extern uint32_t D3D__TextureState[4][32];
extern uint32_t* D3D__IndexData;

// The game's (src/JSRF/Event/HostGlue.cpp): the action being drawn, -1 and a null vtable for none, and its object.
int HostCurrentDrawAction(void** vtable);
void* HostDrawActionObject(void);

}  // extern "C"

// How many ticks the logic has run (host/device.cpp's, with C++ linkage). Only the game thread changes them; it sends
// them to the device thread with the next draw or frame's end (spec M30-D19).
unsigned long HostTicks();
