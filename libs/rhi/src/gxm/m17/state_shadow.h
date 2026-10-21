#pragma once
// M17-D4: the shadow of what libgxm has bound, and the delta a draw needs. libgxm state is sticky across draws and
// scenes, so a draw emits only the calls whose value differs from the shadow. This file is portable (no libgxm include):
// the Vita execution core turns a Delta into sceGxmSet* calls, and the desktop tests check the decisions.
//
// The raster enums (PolygonMode, CullMode, DepthFunc, StencilOp) are plan_types.h's, which carry the SDK's values.
#include <cstdint>

#include <rhi/rhi.h>

#include "gxm/blend_keys.h"
#include "gxm/m17/plan_types.h"

namespace rhi::gxm::m17 {

constexpr unsigned kTextureUnits = 16;        // SCE_GXM_MAX_TEXTURE_UNITS
constexpr unsigned kStreamCount = 2;          // SCE_GXM_MAX_VERTEX_STREAMS
constexpr unsigned kUniformBufferSlots = 2;   // user uniform buffers per stage that M17 uses (BUFFER[0], BUFFER[1])

// A value that is "not needed by this draw": the shadow keeps what it has and the delta does not touch it. Programs,
// stream bases, uniform buffer bases and textures use 0 for it (an unused texture unit, a program with no user buffer).
constexpr uint64_t kUnused = 0;

// The fields of BoundState, one bit each, so the shadow can say which are known and a delta which changed.
enum class Field : uint64_t {
    None = 0,
    VertexProgram = 1ull << 0,
    FragmentProgram = 1ull << 1,    // the base program together with its patched blend and colour mask
    Stream0 = 1ull << 2,
    Stream1 = 1ull << 3,
    VertexBuffer0 = 1ull << 4,
    VertexBuffer1 = 1ull << 5,
    FragmentBuffer0 = 1ull << 6,
    FragmentBuffer1 = 1ull << 7,
    Texture0 = 1ull << 8,           // Texture0 << unit, units 0-15 (bits 8-23): use texture_field()
    Depth = 1ull << 24,             // depth func and depth write together
    Stencil = 1ull << 25,
    Cull = 1ull << 26,
    PolygonMode = 1ull << 27,
    FragmentEnable = 1ull << 28,    // whether the fragment program runs (raster_state.h)
    Viewport = 1ull << 29,
    RegionClip = 1ull << 30,
    VertexDefault = 1ull << 31,     // the reservation of the vertex default uniform buffer, and its last values
    FragmentDefault = 1ull << 32,
};
constexpr Field operator|(Field a, Field b) { return Field(uint64_t(a) | uint64_t(b)); }
constexpr Field operator&(Field a, Field b) { return Field(uint64_t(a) & uint64_t(b)); }
constexpr Field operator~(Field a) { return Field(~uint64_t(a)); }
constexpr Field& operator|=(Field& a, Field b) { return a = a | b; }
constexpr Field& operator&=(Field& a, Field b) { return a = a & b; }
constexpr bool any(Field a) { return uint64_t(a) != 0; }
constexpr Field texture_field(unsigned unit) { return Field(uint64_t(Field::Texture0) << unit); }
constexpr Field stream_field(unsigned stream) { return Field(uint64_t(Field::Stream0) << stream); }
constexpr Field vertex_buffer_field(unsigned slot) { return Field(uint64_t(Field::VertexBuffer0) << slot); }
constexpr Field fragment_buffer_field(unsigned slot) { return Field(uint64_t(Field::FragmentBuffer0) << slot); }
constexpr Field kAllFields = Field((1ull << 33) - 1);

struct StencilBound {
    DepthFunc func = DepthFunc::Always;      // the stencil compare uses the depth compare names
    uint8_t ref = 0, read_mask = 0xFF, write_mask = 0xFF;
    StencilOp fail = StencilOp::Keep, depth_fail = StencilOp::Keep, pass = StencilOp::Keep;
};
bool operator==(const StencilBound& a, const StencilBound& b);

struct DepthBound {
    DepthFunc func = DepthFunc::Always;
    bool write = false;
};
bool operator==(const DepthBound& a, const DepthBound& b);

// sceGxmSetRegionClip: pixels outside [x_min, x_max] x [y_min, y_max] (inclusive) are clipped when `enabled`.
struct RegionClip {
    bool enabled = false;
    uint16_t x_min = 0, y_min = 0, x_max = 0, y_max = 0;
};
bool operator==(const RegionClip& a, const RegionClip& b);

// Everything a draw wants bound. A field the draw does not need holds kUnused (the pointer-like fields) and is skipped.
// The pointer-like fields are opaque identities chosen by the caller: a program id, a slot address, a texture
// revision together with its sampler (libgxm copies a texture's control words by value at sceGxmSetFragmentTexture, so
// the same texture with another sampler is another binding).
struct BoundState {
    uint32_t vertex_program = 0;
    uint32_t fragment_program = 0;
    BlendKey blend;                                  // part of the fragment program: sceGxmShaderPatcherCreateFragmentProgram
    uint64_t stream_base[kStreamCount] = {};
    uint64_t vertex_buffer[kUniformBufferSlots] = {};
    uint64_t fragment_buffer[kUniformBufferSlots] = {};
    uint64_t texture[kTextureUnits] = {};
    DepthBound depth;
    StencilBound stencil;
    CullMode cull = CullMode::None;
    PolygonMode polygon = PolygonMode::TriangleFill;
    bool fragment_enabled = true;
    rhi::Viewport viewport;
    RegionClip region_clip;
    // The per-draw scalars of the default uniform buffers (M17-D6): an identity of the values the draw writes, 0 when
    // the program has none. A reservation is made again after every scene begin and every program change, and
    // otherwise only when this identity differs from the last one written.
    uint64_t vertex_default_values = 0;
    uint64_t fragment_default_values = 0;
};

// What to emit for one draw: the fields in `changed`, with their new values in `to` (the other fields of `to` are
// meaningless). The Vita core emits in this order: programs, stream bases, textures, user buffer bases, depth,
// stencil, cull, polygon mode, fragment enable, viewport, region clip, default reservations.
struct Delta {
    Field changed = Field::None;
    BoundState to;
    bool empty() const { return !any(changed); }
};

class StateShadow {
public:
    // The calls `wanted` needs on top of what is bound. Nothing is changed.
    Delta diff(const BoundState& wanted) const;
    // Records that `delta` was emitted. Setting a program drops both default-buffer reservations unless the delta
    // reserves them again (M17-D6: a reservation lasts until the scene ends or another program is set; the SDK does not
    // say which stage's program, so both stages are treated alike).
    void apply(const Delta& delta);
    // sceGxmBeginScene resets the viewport and region clip and drops the default-buffer reservations (M17-D4). Programs,
    // textures, stream and buffer bases, depth, stencil, cull and polygon mode survive scenes.
    void scene_began();
    // Marks the fields in `mask` unknown, as after code that bound them behind the shadow's back (the clear draws).
    void invalidate(Field mask);

    Field known() const { return known_; }
    const BoundState& state() const { return state_; }

private:
    BoundState state_;
    Field known_ = Field::None;
};

// The polygon mode a primitive draws in: LINE for line lists and strips (without it lines draw black), POINT for point
// lists, FILL otherwise (M17-D4, notes 2026-10-11-m16-gxm-lines.md and -points.md).
PolygonMode polygon_mode_for(rhi::Prim prim);

// The blend that reaches the fragment program for `pipeline`. A zero colour mask would disable the fragment program,
// losing its alpha discard and depth effects (notes 2026-10-10-m16-gxm-raster.md), so such a draw keeps its program,
// writes all four channels and blends ZERO/ONE with ADD, which leaves the target unchanged (M17-D4).
BlendKey effective_blend(const PipelineState& pipeline);

// Spec M18-D4.14: whether `draw`'s fragment program can change nothing, so the draw may run with the fragment program
// disabled (sceGxmSetFrontFragmentProgramEnable): no colour reaches the target (a zero colour mask, or blending ZERO/ONE
// with ADD) and the program cannot discard (a stage program with no alpha test, or one whose alpha test passes for every
// fragment, spec M18-D4.15 rhi::alpha_test_certified; never register combiners). Depth and
// stencil are then the ISP's alone, exactly as with the program (notes 2026-10-10-m16-gxm-raster.md: disabling it loses
// only discard and depth replacement, which such a program does not do). The garage's stencil shadow volumes are such
// draws: Razor counted 4.9M shaded pixels a frame there, at 14 to 16 per screen pixel.
bool fragment_work_unobservable(const rhi::DrawCall& draw);

// The raster fields of `wanted` for a draw: blend, depth, stencil, cull, polygon mode, fragment enable and viewport. The
// caller fills programs, streams, buffers and textures. `depth_attachment` is raster_state()'s (a pass without a depth
// surface ignores the depth and stencil state). `viewport` is the draw's: NV2A draws pass the full target instead.
void set_raster_fields(BoundState& wanted, const rhi::DrawCall& draw, const rhi::Viewport& viewport,
                       bool depth_attachment = true);
// The same, for a caller that has decided fragment_work_unobservable(draw) already (`fragment_free`).
void set_raster_fields(BoundState& wanted, const rhi::DrawCall& draw, const rhi::Viewport& viewport,
                       bool depth_attachment, bool fragment_free);

// The viewport a draw is drawn with (spec M17 "Viewport and orientation"): the full target with depth 0..1 for an NV2A
// draw, whose window-to-clip tail already did the viewport transform, and the draw's own otherwise. A fixed-function
// draw's own viewport starts at the NV2A screen-space offset, (0.53125, 0.53125) for a viewport at the origin (xd3d8
// draw_state.cpp viewport), which GXM's float viewport keeps. GLES2's glViewport takes integers and drops it
// (gles2_backend.cpp), so `gles2_compat` (--gxm-gles2-compat, M17-D1 "Documented differences") truncates the origin
// toward zero as the float-to-GLint conversion does, and keeps the size and the depth range.
rhi::Viewport draw_viewport(const rhi::DrawCall& draw, bool gles2_compat);

// The fields a clear draw (M17-D4a) rebinds behind the shadow: its programs, vertex stream, depth, stencil (the clear
// always sets the stencil function, so an earlier draw's stencil test cannot cut the clear), cull, polygon mode,
// fragment enable, viewport, region clip, and the default reservations its program change drops. Textures and user
// buffer bases are not touched.
Field clear_touched_fields();

}  // namespace rhi::gxm::m17
