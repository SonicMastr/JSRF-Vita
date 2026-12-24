// Jet2's device layer as our code calls it: its entry points, renamed by the header the build forces into its three
// files (rename.h, spec M30-D2), and its own copies of the two state arrays and of D3D__IndexData (spec M30-D4).
//
// The prototypes are Jet2's (host/device.cpp) with plain types: DWORD, UINT, INT, LONG and BOOL are 32 bits and
// __stdcall is nothing on ARM, so they are the same calls.
#pragma once

#include <stdint.h>

extern "C" {

// the recorded entries (and GetTransform, which the game thread answers itself)
void jet2dev_D3DDevice_DrawVertices(uint32_t type, uint32_t first, uint32_t count);
void jet2dev_D3DDevice_DrawVerticesUP(uint32_t type, uint32_t count, const void* data, uint32_t stride);
void jet2dev_D3DDevice_DrawIndexedVertices(uint32_t type, uint32_t count, const void* indices);
void jet2dev_D3DDevice_Begin(uint32_t type);
void jet2dev_D3DDevice_SetVertexData2f(int32_t index, float a, float b);
void jet2dev_D3DDevice_SetVertexData4f(int32_t index, float a, float b, float c, float d);
void jet2dev_D3DDevice_End(void);
void jet2dev_D3DDevice_SetTransform(uint32_t state, const void* matrix);
void jet2dev_D3DDevice_GetTransform(uint32_t state, void* matrix);
void jet2dev_D3DDevice_SetTexture(uint32_t stage, void* texture);
void jet2dev_D3DDevice_SetStreamSource(uint32_t stream, void* buffer, uint32_t stride);
void jet2dev_D3DDevice_SetIndices(void* indices, uint32_t base);
void jet2dev_D3DDevice_SetVertexShader(uint32_t handle);
void jet2dev_D3DDevice_SetVertexShaderConstant(int32_t index, const void* data, uint32_t count);
void jet2dev_D3DDevice_SetShaderConstantMode(uint32_t mode);
int32_t jet2dev_D3DDevice_SetLight(uint32_t index, const void* light);
int32_t jet2dev_D3DDevice_LightEnable(uint32_t index, int32_t enable);
void jet2dev_D3DDevice_SetMaterial(const void* material);
void jet2dev_D3DDevice_SetViewport(const void* viewport);
void jet2dev_D3DDevice_Clear(uint32_t count, const void* rects, uint32_t flags, uint32_t colour, float z,
                             uint32_t stencil);
void jet2dev_HostBackdrop(int on);
void jet2dev_HostEndScene(void);
void jet2dev_HostShrinkScene(void* from, void* to);
void jet2dev_HostBoostPicture(void* bump, void* ghost, void* scene, float fade, uint32_t alpha, const float* matrix,
                              float depth, uint32_t address);

// the device layer's arrays, defined in device_state.cpp (its files are compiled with the renames)
extern uint32_t jet2dev_RenderState[146];
extern uint32_t jet2dev_TextureState[4][32];
extern uint32_t* jet2dev_IndexData;

// Jet2's indexed draw of vertices handed to it, which the game never calls (its real name waits): what a dynamic
// buffer's indexed draw is replayed as (spec M30-D13).
void jet2dev_D3DDevice_DrawIndexedVerticesUP(uint32_t type, uint32_t count, const void* indices, const void* data,
                                             uint32_t stride);

// The split entries (spec M30 section 11), whose real names our code defines (entry_points_resources.cpp).
void jet2dev_D3DVertexBuffer_Lock(void* buffer, uint32_t offset, uint32_t flags_a, uint8_t** data, uint32_t flags_b);
uint32_t jet2dev_D3DResource_Release(void* resource);
void jet2dev_D3DDevice_SetRenderTarget(void* colour, void* depth);
float jet2dev_HostWindowBar(void);
float jet2dev_HostHudBar(void);
// Jet2's AddRef is a direct entry (spec M30-D14), so it keeps its name.
uint32_t D3DResource_AddRef(void* resource);

// inserted into device.cpp (calls_patches.py) for the split entries (spec M30-D13 to D15)
int jet2dev_single_stream(uint32_t handle);                        // whether the handle's layout reads stream 0 alone
void jet2dev_bind_targets(void* colour, void* depth);              // the replay's half of SetRenderTarget
void jet2dev_bound_targets(void** colour, void** depth);
float jet2game_bar(const void* colour, int hud);                   // the bars' answer for a colour target
void* jet2game_take_parent(void* surface);                         // the texture of a level's last reference

// Swap and HostSkipDraw, split entries (spec M30 section 12).
void jet2dev_D3DDevice_Swap(uint32_t flags);
int jet2dev_HostSkipDraw(void);

// inserted into device.cpp after Present (calls_patches.py, spec M30-D18, D19, D21)
void jet2dev_present(int parts);                  // the parts given (JET2_PRESENT_*, device_side.h)
void jet2dev_frame_flags(int menu, int stage);    // the device's copies of the menu and stage flags
void jet2game_frame_flags(int* menu, int* stage);   // the game thread's
int jet2game_tick_rate_pending(void);             // HostSkipDraw is about to change the tick rate

void jet2dev_set_pixel_shader(const void* definition);             // inserted into device.cpp (calls_patches.py)
void jet2_SetTransform_game(uint32_t state, const void* matrix);   // the game's half of SetTransform (calls_patches.py)
int jet2dev_HostCurrentDrawAction(void** vtable);                  // replay.cpp: the last action played
void* jet2dev_HostDrawActionObject(void);

}  // extern "C"

// Jet2's four entries of C++ linkage, which entry_points_cxx.cpp makes after waiting.
void jet2dev_HostSetVSync(bool on);
int jet2dev_HostMaxSamples();
void jet2dev_HostHdrChanged();
void jet2dev_HostHdrPeakChanged();

// The frame-phase marks of the game thread (device/phase_marks.cpp, C++ linkage). Swap makes the present's end for a
// frame in flight, whose game part never reaches the one in Present (spec M30-D20); a recorded draw call makes the
// draw's, since the device thread's own count for nothing.
void jet2_phase_present_end(void);
void jet2_phase_first_draw(void);
