// Every libgxm call the render thread makes, as one plain function each: the seam between the renderer's decisions and
// the hardware. On the Vita each function is inline and calls libgxm directly (no virtual dispatch); on the PC they are
// only declared here, and tests/sink/fake_gxm.cpp defines them as a recording fake, so the tests can assert the exact
// call sequence of a record stream.
//
// Enum values are libgxm's numbers (VitaSDK psp2/gxm.h), so that the state code can be tested on the PC; state_vita.cpp
// checks each one against the SDK header. Section numbers are those of the Graphics Internals Guide.
#pragma once

#include <cstdint>

#include "targets.h"
#include "texture_formats.h"

#include "errors.h"

#ifdef __vita__
#include <psp2/gxm.h>
#include <psp2/kernel/processmgr.h>

#include "targets_vita.h"
#include "textures_vita.h"
#endif

namespace jet2::gxm {

#ifdef __vita__
using GxmContext = SceGxmContext;
using TextureWords = SceGxmTexture;
using ColourSurface = SceGxmColorSurface;
using DepthSurface = SceGxmDepthStencilSurface;
using RenderTarget = SceGxmRenderTarget;
using RenderTargets = jet2gxm::RenderTargetCache;
using SyncObject = SceGxmSyncObject;
#else
// PC stand-ins: the fake writes an id into the first word, which is how its log names them.
struct GxmContext;
struct TextureWords {
    uint32_t words[4];
};
struct ColourSurface {
    uint32_t words[6];
};
struct DepthSurface {
    uint32_t words[6];
};
struct RenderTarget;
struct RenderTargets {
    int unused;
};
struct SyncObject;
#endif

// SceGxmNotification: the GPU writes `value` to `*address` when the scene's vertex or fragment work is done (3.7).
struct Notification {
    volatile uint32_t* address;
    uint32_t value;
};

// What the display callback is given (3.8): the buffer to show and whether to wait for the vertical blank.
struct DisplayEntry {
    void* pixels;
    uint32_t vsync;
    uint64_t queued_us;   // when it entered the queue (now_us), for the flip line
};

// ---- libgxm's values (checked against psp2/gxm.h by state_vita.cpp) ------------------------------------------------
namespace value {
constexpr uint32_t kDepthFuncNever = 0x00000000, kDepthFuncLess = 0x00400000, kDepthFuncAlways = 0x01C00000;
constexpr uint32_t kDepthFuncShift = 22;    // comparison n of gpu.h is n << 22
constexpr uint32_t kStencilFuncShift = 25;  // and n << 25 for the stencil
constexpr uint32_t kStencilFuncAlways = 0x0E000000;
constexpr uint32_t kStencilKeep = 0, kStencilReplace = 2;
constexpr uint32_t kDepthWriteDisabled = 0x00100000, kDepthWriteEnabled = 0;
constexpr uint32_t kCullNone = 0, kCullCw = 1, kCullCcw = 2;
constexpr uint32_t kPolygonFill = 0, kPolygonLine = 0x00008000, kPolygonTriangleLine = 0x00028000;
constexpr uint32_t kPrimitiveTriangles = 0, kPrimitiveLines = 0x04000000, kPrimitiveTriangleStrip = 0x0C000000;
constexpr uint32_t kIndexU16 = 0, kIndexU32 = 0x01000000;
constexpr uint32_t kRegionClipNone = 0, kRegionClipOutside = 0x80000000;
constexpr uint32_t kTwoSidedDisabled = 0, kWClampEnabled = 0x00008000;
constexpr uint32_t kFilterPoint = 0, kFilterLinear = 1;
constexpr uint32_t kMipFilterDisabled = 0, kMipFilterEnabled = 0x00000200;
constexpr uint32_t kAddressRepeat = 0, kAddressMirror = 1, kAddressClamp = 2;
constexpr uint32_t kFragmentProgramEnabled = 0, kFragmentProgramDisabled = 0x00200000;   // SceGxmFragmentProgramMode
}  // namespace value

// ---- the calls ------------------------------------------------------------------------------------------------------
namespace calls {

#ifdef __vita__

// Draw state (4.7 to 4.11). Programs, streams, textures and uniform buffers are sticky: libgxm keeps them until they are
// set again, also across scenes (3.6).
inline void set_vertex_program(GxmContext* c, const void* program) {
    sceGxmSetVertexProgram(c, static_cast<const SceGxmVertexProgram*>(program));
}
inline void set_fragment_program(GxmContext* c, const void* program) {
    sceGxmSetFragmentProgram(c, static_cast<const SceGxmFragmentProgram*>(program));
}
inline int set_vertex_stream(GxmContext* c, uint32_t stream, const void* data) {
    return sceGxmSetVertexStream(c, stream, data);
}
inline int set_vertex_uniform_buffer(GxmContext* c, uint32_t index, const void* data) {
    return sceGxmSetVertexUniformBuffer(c, index, data);
}
inline int set_fragment_uniform_buffer(GxmContext* c, uint32_t index, const void* data) {
    return sceGxmSetFragmentUniformBuffer(c, index, data);
}
// libgxm copies the control words, so `texture` may change after the call (4.10).
inline int set_fragment_texture(GxmContext* c, uint32_t unit, const TextureWords* texture) {
    return sceGxmSetFragmentTexture(c, unit, texture);
}
inline int draw(GxmContext* c, uint32_t primitive, uint32_t index_format, const void* indices, uint32_t count) {
    return sceGxmDraw(c, SceGxmPrimitiveType(primitive), SceGxmIndexFormat(index_format), indices, count);
}

// Fixed-pipe state. Two-sided mode stays off, so the front settings apply to both windings.
inline void set_depth_func(GxmContext* c, uint32_t func) { sceGxmSetFrontDepthFunc(c, SceGxmDepthFunc(func)); }
inline void set_depth_write(GxmContext* c, uint32_t mode) {
    sceGxmSetFrontDepthWriteEnable(c, SceGxmDepthWriteMode(mode));
}
inline void set_stencil_func(GxmContext* c, uint32_t func, uint32_t stencil_fail, uint32_t depth_fail,
                             uint32_t pass, uint8_t compare_mask, uint8_t write_mask) {
    sceGxmSetFrontStencilFunc(c, SceGxmStencilFunc(func), SceGxmStencilOp(stencil_fail), SceGxmStencilOp(depth_fail),
                              SceGxmStencilOp(pass), compare_mask, write_mask);
}
inline void set_stencil_ref(GxmContext* c, uint32_t ref) { sceGxmSetFrontStencilRef(c, ref); }
inline void set_cull_mode(GxmContext* c, uint32_t mode) { sceGxmSetCullMode(c, SceGxmCullMode(mode)); }
inline void set_polygon_mode(GxmContext* c, uint32_t mode) {
    sceGxmSetFrontPolygonMode(c, SceGxmPolygonMode(mode));
}
inline void set_line_width(GxmContext* c, uint32_t pixels) { sceGxmSetFrontPointLineWidth(c, pixels); }
inline void set_depth_bias(GxmContext* c, int factor, int units) { sceGxmSetFrontDepthBias(c, factor, units); }
inline void set_viewport(GxmContext* c, float x_offset, float x_scale, float y_offset, float y_scale, float z_offset,
                         float z_scale) {
    sceGxmSetViewport(c, x_offset, x_scale, y_offset, y_scale, z_offset, z_scale);
}
inline void set_region_clip(GxmContext* c, uint32_t mode, uint32_t x_min, uint32_t y_min, uint32_t x_max,
                            uint32_t y_max) {
    sceGxmSetRegionClip(c, SceGxmRegionClipMode(mode), x_min, y_min, x_max, y_max);
}
inline void set_two_sided(GxmContext* c, uint32_t mode) { sceGxmSetTwoSidedEnable(c, SceGxmTwoSidedMode(mode)); }
// Front faces only: two-sided rendering stays off (DrawState::scene_began), and the back-face call applies only with it
// (Graphics Internals Guide line 2826).
inline void set_fragment_program_enable(GxmContext* c, uint32_t mode) {
    sceGxmSetFrontFragmentProgramEnable(c, SceGxmFragmentProgramMode(mode));
}
inline void set_w_clamp(GxmContext* c, uint32_t mode) { sceGxmSetWClampEnable(c, SceGxmWClampMode(mode)); }

// Scenes and synchronisation (3.6 to 3.8). vertexSyncObject is reserved and stays null.
inline int begin_scene(GxmContext* c, const RenderTarget* target, SyncObject* fragment_sync,
                       const ColourSurface* colour, const DepthSurface* depth) {
    return sceGxmBeginScene(c, 0, target, nullptr, nullptr, fragment_sync, colour, depth);
}
inline int end_scene(GxmContext* c, const Notification* vertex, const Notification* fragment) {
    static_assert(sizeof(Notification) == sizeof(SceGxmNotification), "a notification is libgxm's");
    return sceGxmEndScene(c, reinterpret_cast<const SceGxmNotification*>(vertex),
                          reinterpret_cast<const SceGxmNotification*>(fragment));
}
inline void finish(GxmContext* c) { sceGxmFinish(c); }
inline int notification_wait(const Notification* notification) {
    return sceGxmNotificationWait(reinterpret_cast<const SceGxmNotification*>(notification));
}
inline int pad_heartbeat(const ColourSurface* surface, SyncObject* sync) {
    return sceGxmPadHeartbeat(surface, sync);
}
inline int display_queue_add(SyncObject* old_buffer, SyncObject* new_buffer, const DisplayEntry* entry) {
    return sceGxmDisplayQueueAddEntry(old_buffer, new_buffer, entry);
}

// Textures and surfaces. The sampler settings are applied to a copy of a texture's words.
inline bool texture_init(TextureWords* out, const jet2gxm::TexturePlan& plan, const void* data) {
    std::string err;
    return jet2gxm::init_gxm_texture(*out, plan, data, err);
}
inline bool texture_init_target(TextureWords* out, const jet2gxm::ColourLayout& layout, const uint8_t* memory) {
    std::string err;
    return jet2gxm::init_target_texture(*out, layout, memory, err);
}
// A display buffer (A8B8G8R8, linear, its stride the width) as a texture.
inline bool texture_init_display(TextureWords* out, const void* pixels, uint32_t width, uint32_t height) {
    std::string err;
    return jet2gxm::init_display_texture(*out, static_cast<const uint8_t*>(pixels), width, height, err);
}
inline void texture_set_filters(TextureWords* t, uint32_t min, uint32_t mag, uint32_t mip) {
    note_result("sceGxmTextureSetMinFilter", sceGxmTextureSetMinFilter(t, SceGxmTextureFilter(min)));
    note_result("sceGxmTextureSetMagFilter", sceGxmTextureSetMagFilter(t, SceGxmTextureFilter(mag)));
    note_result("sceGxmTextureSetMipFilter", sceGxmTextureSetMipFilter(t, SceGxmTextureMipFilter(mip)));
}
inline void texture_set_address(TextureWords* t, uint32_t u, uint32_t v) {
    note_result("sceGxmTextureSetUAddrMode", sceGxmTextureSetUAddrMode(t, SceGxmTextureAddrMode(u)));
    note_result("sceGxmTextureSetVAddrMode", sceGxmTextureSetVAddrMode(t, SceGxmTextureAddrMode(v)));
}
inline void texture_set_lod_bias(TextureWords* t, uint32_t bias) { note_result("sceGxmTextureSetLodBias", sceGxmTextureSetLodBias(t, bias)); }
inline void texture_set_mip_count(TextureWords* t, uint32_t count) { note_result("sceGxmTextureSetMipmapCount", sceGxmTextureSetMipmapCount(t, count)); }

inline bool colour_surface_init(ColourSurface* out, const jet2gxm::ColourLayout& layout, uint8_t* memory) {
    std::string err;
    return jet2gxm::init_colour_surface(*out, layout, memory, err);
}
// A 2x multisampled scene's colour surface must downscale, a single-sampled one's must not (that would halve the
// picture: libgxm Reference, SceGxmColorSurfaceScaleMode). The surface is copied into the scene at sceGxmBeginScene
// (Graphics Internals Guide 3.5), so one surface serves scenes of both modes.
inline bool colour_surface_downscale(const ColourSurface* surface) {
    return sceGxmColorSurfaceGetScaleMode(surface) == SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE;
}
inline void colour_surface_set_downscale(ColourSurface* surface, bool downscale) {
    sceGxmColorSurfaceSetScaleMode(surface, downscale ? SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE
                                                      : SCE_GXM_COLOR_SURFACE_SCALE_NONE);
}
inline bool depth_surface_init(DepthSurface* out, const jet2gxm::DepthLayout& layout, uint8_t* memory) {
    std::string err;
    return jet2gxm::init_depth_surface(*out, layout, memory, err);
}
// What the next scene that uses the surface does with it: load it, store it, or start from the background values.
inline void depth_surface_set(DepthSurface* surface, bool load, bool store, float background_depth,
                              uint8_t background_stencil) {
    sceGxmDepthStencilSurfaceSetBackgroundDepth(surface, background_depth);
    sceGxmDepthStencilSurfaceSetBackgroundStencil(surface, background_stencil);
    jet2gxm::set_depth_persistence(*surface, load, store);
}
inline RenderTarget* render_target(RenderTargets* targets, uint32_t width, uint32_t height,
                                   uint32_t scenes_per_frame, bool multisampled) {
    std::string err;
    return targets->get(width, height, scenes_per_frame, multisampled, err);
}
// Only while the GPU is idle.
inline void destroy_render_targets(RenderTargets* targets) { targets->destroy_all(); }

inline uint64_t now_us() { return sceKernelGetProcessTimeWide(); }

#else

void set_vertex_program(GxmContext* c, const void* program);
void set_fragment_program(GxmContext* c, const void* program);
int set_vertex_stream(GxmContext* c, uint32_t stream, const void* data);
int set_vertex_uniform_buffer(GxmContext* c, uint32_t index, const void* data);
int set_fragment_uniform_buffer(GxmContext* c, uint32_t index, const void* data);
int set_fragment_texture(GxmContext* c, uint32_t unit, const TextureWords* texture);
int draw(GxmContext* c, uint32_t primitive, uint32_t index_format, const void* indices, uint32_t count);

void set_depth_func(GxmContext* c, uint32_t func);
void set_depth_write(GxmContext* c, uint32_t mode);
void set_stencil_func(GxmContext* c, uint32_t func, uint32_t stencil_fail, uint32_t depth_fail, uint32_t pass,
                      uint8_t compare_mask, uint8_t write_mask);
void set_stencil_ref(GxmContext* c, uint32_t ref);
void set_cull_mode(GxmContext* c, uint32_t mode);
void set_polygon_mode(GxmContext* c, uint32_t mode);
void set_line_width(GxmContext* c, uint32_t pixels);
void set_depth_bias(GxmContext* c, int factor, int units);
void set_viewport(GxmContext* c, float x_offset, float x_scale, float y_offset, float y_scale, float z_offset,
                  float z_scale);
void set_region_clip(GxmContext* c, uint32_t mode, uint32_t x_min, uint32_t y_min, uint32_t x_max, uint32_t y_max);
void set_two_sided(GxmContext* c, uint32_t mode);
void set_fragment_program_enable(GxmContext* c, uint32_t mode);
void set_w_clamp(GxmContext* c, uint32_t mode);

int begin_scene(GxmContext* c, const RenderTarget* target, SyncObject* fragment_sync, const ColourSurface* colour,
                const DepthSurface* depth);
int end_scene(GxmContext* c, const Notification* vertex, const Notification* fragment);
void finish(GxmContext* c);
int notification_wait(const Notification* notification);
int pad_heartbeat(const ColourSurface* surface, SyncObject* sync);
int display_queue_add(SyncObject* old_buffer, SyncObject* new_buffer, const DisplayEntry* entry);

bool texture_init(TextureWords* out, const jet2gxm::TexturePlan& plan, const void* data);
bool texture_init_target(TextureWords* out, const jet2gxm::ColourLayout& layout, const uint8_t* memory);
bool texture_init_display(TextureWords* out, const void* pixels, uint32_t width, uint32_t height);
void texture_set_filters(TextureWords* t, uint32_t min, uint32_t mag, uint32_t mip);
void texture_set_address(TextureWords* t, uint32_t u, uint32_t v);
void texture_set_lod_bias(TextureWords* t, uint32_t bias);
void texture_set_mip_count(TextureWords* t, uint32_t count);

bool colour_surface_init(ColourSurface* out, const jet2gxm::ColourLayout& layout, uint8_t* memory);
bool colour_surface_downscale(const ColourSurface* surface);
void colour_surface_set_downscale(ColourSurface* surface, bool downscale);
bool depth_surface_init(DepthSurface* out, const jet2gxm::DepthLayout& layout, uint8_t* memory);
void depth_surface_set(DepthSurface* surface, bool load, bool store, float background_depth,
                       uint8_t background_stencil);
RenderTarget* render_target(RenderTargets* targets, uint32_t width, uint32_t height, uint32_t scenes_per_frame,
                            bool multisampled);
void destroy_render_targets(RenderTargets* targets);

uint64_t now_us();

#endif

}  // namespace calls
}  // namespace jet2::gxm
