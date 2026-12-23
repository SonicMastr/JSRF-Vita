// The recorded entries and D3DDevice_GetTransform (spec M30-D1, D5): the names the game calls. Each records the call for
// the device thread, or makes it at once on the calling thread (inline and check mode, off the game thread, or a record
// too large for the ring). A recorded call that can draw sends the state words and the draw's action first.
//
// `return jet2dev_...;` in a void function makes the call and returns.
#include "entry_points.h"

#include <string.h>

#include "device_layer.h"
#include "game_side.h"
#include "records.h"
#include "recording.h"
#include "replay.h"
#include "sizes.h"

using namespace jet2::calls;

namespace {

// An XResource's Data, its second word (Jet2 host/xd3d.h; sizes.h).
uint32_t* index_data_of(const void* resource) {
    uint32_t data;
    memcpy(&data, static_cast<const uint8_t*>(resource) + kResourceDataOffset, sizeof data);
    return reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(data));
}

}  // namespace

extern "C" {

// ---- draws --------------------------------------------------------------------------------------------------------
// noinline: their return address is the game's call, which the device layer's verifier names in its log.

__attribute__((noinline)) void D3DDevice_DrawVertices(uint32_t type, uint32_t first, uint32_t count) {
    void* caller = __builtin_return_address(0);
    if (!on_game_thread("D3DDevice_DrawVertices")) return jet2dev_D3DDevice_DrawVertices(type, first, count);
    sync_point();
    if (recorded(DrawVertices{{}, type, first, count, caller})) return;
    const PlayedDraw draw(caller);
    jet2dev_D3DDevice_DrawVertices(type, first, count);
}

__attribute__((noinline)) void D3DDevice_DrawVerticesUP(uint32_t type, uint32_t count, const void* data,
                                                        uint32_t stride) {
    void* caller = __builtin_return_address(0);
    if (!on_game_thread("D3DDevice_DrawVerticesUP"))
        return jet2dev_D3DDevice_DrawVerticesUP(type, count, data, stride);
    sync_point();
    // the vertices are the caller's: a record holds a copy (spec M30-D8)
    if (recorded(DrawVerticesUP{{}, type, count, stride, caller}, data, uint64_t(count) * stride)) return;
    const PlayedDraw draw(caller);
    jet2dev_D3DDevice_DrawVerticesUP(type, count, data, stride);
}

__attribute__((noinline)) void D3DDevice_DrawIndexedVertices(uint32_t type, uint32_t count, const void* indices) {
    void* caller = __builtin_return_address(0);
    if (!on_game_thread("D3DDevice_DrawIndexedVertices"))
        return jet2dev_D3DDevice_DrawIndexedVertices(type, count, indices);
    sync_point();
    if (recorded(DrawIndexedVertices{{}, type, count, indices, caller})) return;
    const PlayedDraw draw(caller);
    jet2dev_D3DDevice_DrawIndexedVertices(type, count, indices);
}

__attribute__((noinline)) void D3DDevice_End(void) {
    void* caller = __builtin_return_address(0);
    if (!on_game_thread("D3DDevice_End")) return jet2dev_D3DDevice_End();
    sync_point();
    if (recorded(End{{}, caller})) return;
    const PlayedDraw draw(caller);
    jet2dev_D3DDevice_End();
}

void D3DDevice_Clear(uint32_t count, const void* rects, uint32_t flags, uint32_t colour, float z, uint32_t stencil) {
    if (!on_game_thread("D3DDevice_Clear"))
        return jet2dev_D3DDevice_Clear(count, rects, flags, colour, z, stencil);
    sync_point();
    const uint64_t rect_bytes = rects ? uint64_t(count) * kRectBytes : 0;
    if (recorded(Clear{{}, count, flags, colour, z, stencil, static_cast<uint32_t>(rect_bytes)}, rects, rect_bytes))
        return;
    jet2dev_D3DDevice_Clear(count, rects, flags, colour, z, stencil);
}

void HostEndScene(void) {
    if (!on_game_thread("HostEndScene")) return jet2dev_HostEndScene();
    sync_point();
    if (recorded(EndScene{{}})) return;
    jet2dev_HostEndScene();
}

// ---- immediate vertices --------------------------------------------------------------------------------------------

void D3DDevice_Begin(uint32_t type) {
    if (on_game_thread("D3DDevice_Begin") && recorded(Begin{{}, type})) return;
    jet2dev_D3DDevice_Begin(type);
}

void D3DDevice_SetVertexData2f(int32_t index, float a, float b) {
    if (on_game_thread("D3DDevice_SetVertexData2f") && recorded(VertexData2f{{}, index, a, b})) return;
    jet2dev_D3DDevice_SetVertexData2f(index, a, b);
}

void D3DDevice_SetVertexData4f(int32_t index, float a, float b, float c, float d) {
    if (on_game_thread("D3DDevice_SetVertexData4f") && recorded(VertexData4f{{}, index, a, b, c, d})) return;
    jet2dev_D3DDevice_SetVertexData4f(index, a, b, c, d);
}

// ---- state ---------------------------------------------------------------------------------------------------------

void D3DDevice_SetTransform(uint32_t state, const void* matrix) {
    if (!on_game_thread("D3DDevice_SetTransform")) return jet2dev_D3DDevice_SetTransform(state, matrix);
    keep_transform(state, matrix);
    if (!recorded(SetTransform{{}, state}, matrix, kMatrixBytes)) jet2dev_D3DDevice_SetTransform(state, matrix);
    // the game's culling reads what a projection widens before the replay would get there (spec M30-D5)
    jet2_SetTransform_game(state, matrix);
}

// The "game" class: Jet2 stores the matrices unchanged, so the game thread's copy is the same value.
void D3DDevice_GetTransform(uint32_t state, void* matrix) {
    if (!on_game_thread("D3DDevice_GetTransform")) return jet2dev_D3DDevice_GetTransform(state, matrix);
    copy_transform(state, matrix);
}

void D3DDevice_SetTexture(uint32_t stage, void* texture) {
    if (on_game_thread("D3DDevice_SetTexture") && recorded(SetTexture{{}, stage, texture})) return;
    jet2dev_D3DDevice_SetTexture(stage, texture);
}

void D3DDevice_SetStreamSource(uint32_t stream, void* buffer, uint32_t stride) {
    if (on_game_thread("D3DDevice_SetStreamSource") && recorded(SetStreamSource{{}, stream, buffer, stride})) return;
    jet2dev_D3DDevice_SetStreamSource(stream, buffer, stride);
}

void D3DDevice_SetIndices(void* indices, uint32_t base) {
    if (!on_game_thread("D3DDevice_SetIndices")) return jet2dev_D3DDevice_SetIndices(indices, base);
    // the game reads D3D__IndexData in its next statement (spec M30-D5); the device layer sets its own copy
    D3D__IndexData = indices ? index_data_of(indices) : nullptr;
    if (recorded(SetIndices{{}, indices, base})) return;
    jet2dev_D3DDevice_SetIndices(indices, base);
}

void D3DDevice_SetVertexShader(uint32_t handle) {
    if (on_game_thread("D3DDevice_SetVertexShader") && recorded(SetVertexShader{{}, handle})) return;
    jet2dev_D3DDevice_SetVertexShader(handle);
}

void D3DDevice_SetVertexShaderConstant(int32_t index, const void* data, uint32_t count) {
    if (!on_game_thread("D3DDevice_SetVertexShaderConstant"))
        return jet2dev_D3DDevice_SetVertexShaderConstant(index, data, count);
    // as Jet2's: a first register outside the 192 does nothing, and a count past the last one is cut
    if (index < -kConstantRegisterBias || index >= kConstantRegisters - kConstantRegisterBias) return;
    const uint32_t registers_left = static_cast<uint32_t>(kConstantRegisters - kConstantRegisterBias - index);
    if (count > registers_left) count = registers_left;
    if (recorded(SetVertexShaderConstant{{}, index, count}, data, uint64_t(count) * kRegisterBytes)) return;
    jet2dev_D3DDevice_SetVertexShaderConstant(index, data, count);
}

void D3DDevice_SetShaderConstantMode(uint32_t mode) {
    if (on_game_thread("D3DDevice_SetShaderConstantMode") && recorded(SetShaderConstantMode{{}, mode})) return;
    jet2dev_D3DDevice_SetShaderConstantMode(mode);
}

int32_t D3DDevice_SetLight(uint32_t index, const void* light) {
    const uint32_t bytes = light ? kLightBytes : 0;
    if (!on_game_thread("D3DDevice_SetLight") || !recorded(SetLight{{}, index, bytes}, light, bytes))
        jet2dev_D3DDevice_SetLight(index, light);
    return 0;   // Jet2 answers S_OK, and the game reads it
}

int32_t D3DDevice_LightEnable(uint32_t index, int32_t enable) {
    if (!on_game_thread("D3DDevice_LightEnable") || !recorded(LightEnable{{}, index, uint32_t(enable)}))
        jet2dev_D3DDevice_LightEnable(index, enable);
    return 0;
}

void D3DDevice_SetMaterial(const void* material) {
    const uint32_t bytes = material ? kMaterialBytes : 0;
    if (on_game_thread("D3DDevice_SetMaterial") && recorded(SetMaterial{{}, bytes}, material, bytes)) return;
    jet2dev_D3DDevice_SetMaterial(material);
}

void D3DDevice_SetViewport(const void* viewport) {
    const uint32_t bytes = viewport ? kViewportBytes : 0;
    if (on_game_thread("D3DDevice_SetViewport") && recorded(SetViewport{{}, bytes}, viewport, bytes)) return;
    jet2dev_D3DDevice_SetViewport(viewport);
}

void HostBackdrop(int on) {
    if (on_game_thread("HostBackdrop") && recorded(Backdrop{{}, on})) return;
    jet2dev_HostBackdrop(on);
}

}  // extern "C"
