// The names the game calls that our code defines (entry_points.cpp, entry_points_resources.cpp and
// entry_points_cxx.cpp): the recorded entries, D3DDevice_GetTransform, the split entries and the four typed waiting
// entries, with Jet2's prototypes in plain types. The other waiting entries are the build's trampolines.
#pragma once

#include <stddef.h>
#include <stdint.h>

extern "C" {

void D3DDevice_DrawVertices(uint32_t type, uint32_t first, uint32_t count);
void D3DDevice_DrawVerticesUP(uint32_t type, uint32_t count, const void* data, uint32_t stride);
void D3DDevice_DrawIndexedVertices(uint32_t type, uint32_t count, const void* indices);
void D3DDevice_Begin(uint32_t type);
void D3DDevice_SetVertexData2f(int32_t index, float a, float b);
void D3DDevice_SetVertexData4f(int32_t index, float a, float b, float c, float d);
void D3DDevice_End(void);
void D3DDevice_SetTransform(uint32_t state, const void* matrix);
void D3DDevice_GetTransform(uint32_t state, void* matrix);
void D3DDevice_SetTexture(uint32_t stage, void* texture);
void D3DDevice_SetStreamSource(uint32_t stream, void* buffer, uint32_t stride);
void D3DDevice_SetIndices(void* indices, uint32_t base);
void D3DDevice_SetVertexShader(uint32_t handle);
void D3DDevice_SetVertexShaderConstant(int32_t index, const void* data, uint32_t count);
void D3DDevice_SetShaderConstantMode(uint32_t mode);
int32_t D3DDevice_SetLight(uint32_t index, const void* light);
int32_t D3DDevice_LightEnable(uint32_t index, int32_t enable);
void D3DDevice_SetMaterial(const void* material);
void D3DDevice_SetViewport(const void* viewport);
void D3DDevice_Clear(uint32_t count, const void* rects, uint32_t flags, uint32_t colour, float z, uint32_t stencil);
void HostBackdrop(int on);
void HostEndScene(void);
void HostShrinkScene(void* from, void* to);
int HostBoostCheck(void);
void HostBoostPicture(void* bump, void* ghost, void* scene, float fade, uint32_t alpha, const float* matrix,
                      float depth, uint32_t address);

// The split entries (spec M30 section 11; entry_points_resources.cpp).
void D3DVertexBuffer_Lock(void* buffer, uint32_t offset, uint32_t flags_a, uint8_t** data, uint32_t flags_b);
uint32_t D3DResource_Release(void* resource);
void D3DDevice_SetRenderTarget(void* colour, void* depth);
float HostWindowBar(void);
float HostHudBar(void);
// The frame's split entries (spec M30 section 12; entry_points_frame.cpp).
void D3DDevice_Swap(uint32_t flags);
int HostSkipDraw(void);

// The port's own, for the game's loops over a skeleton (game/bone_palette.h): the constants of `count` bones in one call.
// Registers first + 4 * i on get matrices[16 * i .. 16 * i + 15] transposed, as `count` calls of
// D3DDevice_SetVertexShaderConstant(first + 4 * i, the transposed matrix, 4) would leave them.
// `first` is a register's index, -96 to 95, as there (the game passes 11); with any other, nothing is set.
void jet2_SetBonePalette(int32_t first, const float* matrices, uint32_t count);

// The port's own, for the game's meshes (game/mesh_patches.py, CBufferEntryList::DrawEntryRange): SetStreamSource(0,
// vertices, stride), SetIndices(indices, 0) and DrawIndexedVertices(type, count, D3D__IndexData + first_index, in
// indices of 2 bytes) in one call, from a record of what they look up (mesh_records.h). False: nothing was done, and the
// game makes the three calls (another thread, inline mode, nothing to draw, a dynamic vertex buffer, JET2_M48_MESH_CALL
// off).
bool jet2_draw_mesh(void* vertices, void* indices, uint32_t stride, uint32_t type, uint32_t count,
                    uint32_t first_index);

}  // extern "C"

// The line HostBoostCheck logs, once, when the state asks for the game's two draws: its state words, cut to `size`.
namespace jet2::calls {
void describe_two_draws(char* line, size_t size);
}

// The four waiting entries of C++ linkage (entry_points_cxx.cpp), with Jet2's prototypes.
void HostSetVSync(bool on);
int HostMaxSamples();
void HostHdrChanged();
void HostHdrPeakChanged();
