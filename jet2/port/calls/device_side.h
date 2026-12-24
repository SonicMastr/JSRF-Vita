// What the patched host/device.cpp (calls_patches.py), device/hooks.cpp and host/renderer.cpp call. Defined in
// engine.cpp, jet2_calls_boost_programs in entry_points.cpp.
#pragma once

#include <stddef.h>
#include <stdint.h>

// Which parts of Jet2's Present a call runs (spec M30-D18): the device part draws the frame's end and shows it, the
// game part paces the game, counts its tick and reads its menu and stage flags.
enum { JET2_PRESENT_DEVICE = 1, JET2_PRESENT_GAME = 2, JET2_PRESENT_BOTH = 3 };

extern "C" {

// Before the game thread changes what the device thread draws with (spec M30-D21): returns once every record has been
// played. At once when nothing is unplayed, or when the caller is not the game thread in thread mode.
void jet2_calls_wait_played(void);

// The ticks of the game's logic (spec M30-D19): in thread mode, away from the game thread, the ticks that the frame
// being drawn had when the game recorded it; else HostTicks(). The frame digest reads them.
unsigned long jet2_calls_ticks(void);

// CreateVertexShader, for each constant token of the declaration: the program writes these registers (raw, 0..191)
// whenever it is selected (held_constants.h).
void jet2_calls_program_constants(uint32_t first, uint32_t count);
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
// Whether the renderer has the programs of the boost's one draw (device/boost_shader.h), told when it is made. Without
// them HostBoostCheck answers no, so that the game draws its own two quads.
void jet2_calls_boost_programs(int held);

}  // extern "C"
