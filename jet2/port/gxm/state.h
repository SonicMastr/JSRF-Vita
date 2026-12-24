// gpu.h's draw state, samplers, viewport and scissor as libgxm calls, through shadows that issue only what changed.
// The meaning of every gpu.h value is the one Jet2's gpu_vulkan.cpp gives it (clockwise front faces, reversed depth
// already applied by device.cpp, depth writes only with depthEnable).
//
// What libgxm keeps across scenes (Graphics Internals Guide 3.5 and 3.6): everything set here is sticky, except that
// sceGxmBeginScene resets the region clip to the valid region and the viewport. scene_began() forgets those two, and
// sets two-sided mode off and W clamping on again, which the renderer depends on. Uniform buffer addresses, streams,
// programs and textures stay (3.6 names the reserved default uniform buffer as the exception, and this renderer does
// not use it: uniforms are bound with sceGxmSet*UniformBuffer).
#pragma once

#include <cstdint>

#include "gpu.h"
#include "gxm_calls.h"

namespace jet2::gxm {

// The tile of the region clip (psp2/gxm.h SCE_GXM_TILE_SIZEX): a scissor clips to whole tiles.
constexpr uint32_t kTilePixels = 32;

// What gpu.h asks for that libgxm cannot do, or does only approximately. Counted, and named in the frame log.
enum class Gap : uint8_t {
    kPointList,               // no program writes PSIZE, which points need: the draw is skipped
    kAddressBorder,           // border colour needs border texels in the layout: clamped instead
    kAnisotropy,              // no anisotropic filtering: linear
    kMirrorOnLinear,          // a linear (render target) texture has no mirror mode: clamped
    kWrapOnNpotLinear,        // nor repeat on a size that is not a power of two
    kLodBias,                 // not an eighth in [-3.875, 4]: rounded
    kMaxLod,                  // a fractional level limit: whole levels
    kScissorNotTileAligned,   // the region clip works on 32x32 tiles: a finer scissor is coarser here
    kDepthBias,               // passed to libgxm's units, whose scale is not D3D's
    kSampleDepth,             // a depth buffer used as a texture: white instead
    kSmallDepth,              // a depth buffer smaller than the colour target: drawn without it
    kCount
};
const char* gap_name(Gap gap);

struct Gaps {
    uint32_t count[static_cast<int>(Gap::kCount)] = {};
    void add(Gap gap) { ++count[static_cast<int>(gap)]; }
    uint32_t of(Gap gap) const { return count[static_cast<int>(gap)]; }
};

constexpr uint32_t kNoPrimitive = 0xFFFFFFFF;
// SceGxmPrimitiveType of a gpu::Topology. Line strips are drawn as lines (the sink expands the indices); points are
// kNoPrimitive.
uint32_t primitive_of(uint8_t topology);

// The fixed-pipe state the render thread has set on the context. About 40 words of shadow.
class DrawState {
public:
    // Call right after every sceGxmBeginScene (see above).
    void scene_began(GxmContext* context);
    // Depth, stencil, cull, polygon mode and depth bias of a draw. `depth_attached`: the draw has a depth buffer;
    // without one there is no depth test, depth write or stencil.
    void apply(GxmContext* context, const gpu::State& state, bool depth_attached, uint8_t stencil_ref, Gaps& gaps);
    // x, y, width, height in pixels, depth 0 to 1 (gpu.h Draw::viewport).
    void set_viewport(GxmContext* context, const float viewport[4]);
    // Region clip for a scissor rectangle in a target of that size. False when nothing is left: skip the draw.
    bool set_scissor(GxmContext* context, const RECT& scissor, uint32_t width, uint32_t height, Gaps& gaps);
    // Turns the fragment program off for the next draws, or on again. Off is for a draw whose colour goes nowhere and
    // whose program neither discards nor writes depth, which would be lost with it (Graphics Internals Guide line 306).
    // The context keeps the setting like the rest of the state (line 559), also over scenes. True when it is off.
    bool set_fragment_off(GxmContext* context, bool off);
    // False keeps every program running: the second drawing of the frame check (JET2_GXM_DISCARD=check).
    void allow_fragment_off(bool allow) { fragment_off_allowed_ = allow; }

private:
    // The bytes of the last state applied, so a repeated draw costs one compare.
    gpu::State last_{};
    bool last_attached_ = false;
    uint8_t last_ref_ = 0;
    bool applied_ = false;

    // The words as set on the context; kUnset is no value libgxm takes.
    static constexpr uint32_t kUnset = 0xFFFFFFFF;
    uint32_t depth_func_ = kUnset, depth_write_ = kUnset;
    uint32_t stencil_ops_ = kUnset, stencil_masks_ = kUnset, stencil_ref_ = kUnset;
    uint32_t cull_ = kUnset, polygon_ = kUnset, bias_ = kUnset;
    uint32_t fragment_mode_ = kUnset;
    bool fragment_off_allowed_ = true;
    bool line_width_set_ = false;
    uint32_t viewport_[4] = {kUnset, kUnset, kUnset, kUnset};
    uint32_t clip_min_ = kUnset, clip_max_ = kUnset;
};

// What a sampler needs to know of its texture.
struct TextureShapeFacts {
    uint32_t levels = 1;    // levels in the texture
    bool cube = false;
    bool linear = false;    // a render target's linear layout
    bool npot = false;      // width or height not a power of two
};

struct SamplerWords {
    uint32_t min = 0, mag = 0, mip = 0;
    uint32_t u = 0, v = 0;
    uint32_t mip_count = 1;
    uint32_t lod_bias = 31;   // libgxm's control word: bias * 8 + 31, 0 to 63
};
SamplerWords sampler_words(const gpu::Sampler& sampler, const TextureShapeFacts& texture, Gaps& gaps);

// The bound programs, stream, uniform buffers and textures.
class Bindings {
public:
    static constexpr uint32_t kUnits = 4;

    void programs(GxmContext* context, const void* vertex, const void* fragment);
    void stream(GxmContext* context, const void* data);
    void vertex_uniforms(GxmContext* context, const void* data);
    void fragment_uniforms(GxmContext* context, const void* data);
    // Sets unit `unit` to `words` (the texture's control words without sampler settings) with the sampler applied,
    // unless the same texture (`identity`, never 0, unique for each texture ever made) with the same sampler is bound.
    void texture(GxmContext* context, uint32_t unit, uint32_t identity, const TextureWords& words,
                 const TextureShapeFacts& facts, const gpu::Sampler& sampler, Gaps& gaps);

private:
    struct Unit {
        uint32_t identity = 0;
        gpu::Sampler sampler{};
    };
    const void* vertex_program_ = nullptr;
    const void* fragment_program_ = nullptr;
    const void* stream_ = nullptr;
    const void* vertex_uniforms_ = nullptr;
    const void* fragment_uniforms_ = nullptr;
    Unit units_[kUnits];
};

}  // namespace jet2::gxm
