// What the patched host/device.cpp (calls_patches.py) and device/hooks.cpp call. Defined in engine.cpp.
#pragma once

#include <stddef.h>
#include <stdint.h>

extern "C" {

// The end of InitState: the device's initial state is in the game's arrays (spec M30-D4).
void jet2_calls_state_initialised(void);
// The end of D3DDevice_SetPixelShader: the device layer's shader is this definition (spec M30-D5).
void jet2_calls_pixel_shader(const void* definition);
// The end of ResetSizes: the device layer has bound these targets (spec M30-D14).
void jet2_calls_targets_bound(void* colour, void* depth);
// The caller of the draw being made, when one is; else `fallback` (DrawScope).
void* jet2_calls_draw_caller(void* fallback);
// check mode (spec M30-D10): a draw that is not kept reads these bytes of the game's memory. Nothing in other modes.
void jet2_calls_read(const void* memory, size_t bytes);
// First line of jet2_memory_written and jet2_memory_releasing: the game is about to change memory (spec M30-D8).
void jet2_calls_before_announcement(void);
// The start of a waiting entry (spec M30-D1): the build's trampolines and the typed C++ stubs.
void jet2_calls_enter_waiting(uint32_t index);

}  // extern "C"
