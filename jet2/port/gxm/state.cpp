#include "state.h"

#include <cmath>
#include <cstring>

#include "../device/compare.h"
#include "../profile/ab_switch.h"

namespace jet2::gxm {
namespace {

// M41: the compares each draw makes of its state, viewport and samplers are words in core registers, not calls of
// newlib's memcmp (a loop with a branch a word). Off: memcmp.
jet2::ab::Switch compare_words("JET2_M41_COMPARE");

template <uint32_t Size>
bool same_bytes(const void* a, const void* b) {
    static_assert(Size % 4 == 0, "");
    return compare_words.on() ? !jet2::device::words_differ_few<Size / 4>(a, b) : std::memcmp(a, b, Size) == 0;
}

// The tile of the region clip (psp2/gxm.h SCE_GXM_TILE_SIZEX).
constexpr uint32_t kTilePixels = 32;

uint32_t address_word(uint8_t mode, const TextureShapeFacts& texture, Gaps& gaps) {
    if (texture.cube) return value::kAddressClamp;   // a cube map has no coordinate outside its face
    switch (mode) {
        case gpu::ADDRESS_WRAP:
            if (texture.linear && texture.npot) {
                gaps.add(Gap::kWrapOnNpotLinear);
                return value::kAddressClamp;
            }
            return value::kAddressRepeat;
        case gpu::ADDRESS_MIRROR:
            if (texture.linear) {
                gaps.add(Gap::kMirrorOnLinear);
                return value::kAddressClamp;
            }
            return value::kAddressMirror;
        case gpu::ADDRESS_BORDER:
            gaps.add(Gap::kAddressBorder);
            return value::kAddressClamp;
        default:
            return value::kAddressClamp;
    }
}

// The control word's bias field is 6 bits around 31, one unit an eighth of a level (our M17 finding, sampler_words.cpp).
uint32_t lod_bias_word(float bias, Gaps& gaps) {
    float eighths = std::round(bias * 8.0f);
    if (!(eighths >= -31.0f)) eighths = -31.0f;   // also a NaN
    if (eighths > 32.0f) eighths = 32.0f;
    if (eighths != bias * 8.0f) gaps.add(Gap::kLodBias);
    return static_cast<uint32_t>(static_cast<int>(eighths) + 31);
}

}  // namespace

const char* gap_name(Gap gap) {
    static const char* const kNames[] = {"point_list",     "address_border",  "anisotropy",
                                         "mirror_linear",  "wrap_npot_linear", "lod_bias",
                                         "max_lod",        "scissor_tiles",   "depth_bias",
                                         "sample_depth",   "small_depth"};
    static_assert(sizeof kNames / sizeof kNames[0] == static_cast<int>(Gap::kCount), "a name a gap");
    return kNames[static_cast<int>(gap)];
}

uint32_t primitive_of(uint8_t topology) {
    switch (topology) {
        case gpu::TOPOLOGY_TRIANGLES: return value::kPrimitiveTriangles;
        case gpu::TOPOLOGY_TRIANGLE_STRIP: return value::kPrimitiveTriangleStrip;
        case gpu::TOPOLOGY_LINES:
        case gpu::TOPOLOGY_LINE_STRIP: return value::kPrimitiveLines;
        default: return kNoPrimitive;
    }
}

void DrawState::scene_began(GxmContext* context) {
    calls::set_two_sided(context, value::kTwoSidedDisabled);
    // Without the clamp a vertex behind the eye flips the winding libgxm culls by (M17 spike note "W clamp").
    calls::set_w_clamp(context, value::kWClampEnabled);
    viewport_[0] = viewport_[1] = viewport_[2] = viewport_[3] = kUnset;
    clip_min_ = clip_max_ = kUnset;
}

void DrawState::apply(GxmContext* context, const gpu::State& state, bool depth_attached, uint8_t stencil_ref,
                      Gaps& gaps) {
    if (applied_ && depth_attached == last_attached_ && stencil_ref == last_ref_ &&
        same_bytes<sizeof state>(&state, &last_))
        return;
    last_ = state;
    last_attached_ = depth_attached;
    last_ref_ = stencil_ref;
    applied_ = true;

    const bool depth = depth_attached && state.depthEnable;
    const uint32_t func = depth ? uint32_t{state.depthFunc} << value::kDepthFuncShift : value::kDepthFuncAlways;
    const uint32_t write = depth && state.depthWrite ? value::kDepthWriteEnabled : value::kDepthWriteDisabled;
    if (func != depth_func_) calls::set_depth_func(context, depth_func_ = func);
    if (write != depth_write_) calls::set_depth_write(context, depth_write_ = write);

    const bool stencil = depth_attached && state.stencilEnable;
    // gpu.h numbers comparisons and operations as libgxm orders its values.
    const uint32_t compare = stencil ? state.stencilFunc : 7u;
    const uint32_t fail = stencil ? state.stencilFail : value::kStencilKeep;
    const uint32_t depth_fail = stencil ? state.stencilDepthFail : value::kStencilKeep;
    const uint32_t pass = stencil ? state.stencilPass : value::kStencilKeep;
    const uint32_t read = stencil ? state.stencilRead : 0;
    const uint32_t mask = stencil ? state.stencilWrite : 0;
    const uint32_t ops = compare | fail << 4 | depth_fail << 8 | pass << 12;
    const uint32_t masks = read | mask << 8;
    if (ops != stencil_ops_ || masks != stencil_masks_) {
        stencil_ops_ = ops;
        stencil_masks_ = masks;
        calls::set_stencil_func(context, compare << value::kStencilFuncShift, fail, depth_fail, pass,
                                static_cast<uint8_t>(read), static_cast<uint8_t>(mask));
    }
    const uint32_t ref = stencil ? stencil_ref : 0;
    if (ref != stencil_ref_ && (stencil || stencil_ref_ == kUnset)) calls::set_stencil_ref(context, stencil_ref_ = ref);

    // Front faces are clockwise on screen: culling the front culls clockwise triangles.
    const uint32_t cull = state.cull == gpu::CULL_FRONT  ? value::kCullCw
                          : state.cull == gpu::CULL_BACK ? value::kCullCcw
                                                         : value::kCullNone;
    if (cull != cull_) calls::set_cull_mode(context, cull_ = cull);

    const bool lines = state.topology == gpu::TOPOLOGY_LINES || state.topology == gpu::TOPOLOGY_LINE_STRIP;
    const uint32_t polygon = lines           ? value::kPolygonLine
                             : state.wireframe ? value::kPolygonTriangleLine
                                               : value::kPolygonFill;
    if (polygon != polygon_) {
        calls::set_polygon_mode(context, polygon_ = polygon);
        if (polygon != value::kPolygonFill && !line_width_set_) {
            calls::set_line_width(context, 1);
            line_width_set_ = true;
        }
    }

    const uint32_t bias = static_cast<uint32_t>(state.depthBias);
    if (bias != bias_) {
        if (state.depthBias != 0) gaps.add(Gap::kDepthBias);
        calls::set_depth_bias(context, 0, state.depthBias);
        bias_ = bias;
    }
}

void DrawState::set_viewport(GxmContext* context, const float viewport[4]) {
    // compared as bits, straight from the draw's floats: a copy to the stack first went through NEON
    static_assert(sizeof viewport_ == 4 * sizeof(float), "");
    if (same_bytes<sizeof viewport_>(viewport, viewport_)) return;
    std::memcpy(viewport_, viewport, sizeof viewport_);
    const float half_width = viewport[2] * 0.5f, half_height = viewport[3] * 0.5f;
    // D3D clip space has y up and z from 0 to w. The programs output it as it is, so the viewport flips y and passes
    // z / w through.
    calls::set_viewport(context, viewport[0] + half_width, half_width, viewport[1] + half_height, -half_height, 0.0f,
                        1.0f);
}

bool DrawState::set_scissor(GxmContext* context, const RECT& scissor, uint32_t width, uint32_t height, Gaps& gaps) {
    const long left = scissor.left > 0 ? scissor.left : 0;
    const long top = scissor.top > 0 ? scissor.top : 0;
    const long right = scissor.right < static_cast<long>(width) ? scissor.right : static_cast<long>(width);
    const long bottom = scissor.bottom < static_cast<long>(height) ? scissor.bottom : static_cast<long>(height);
    if (right <= left || bottom <= top) return false;

    const bool all = left == 0 && top == 0 && right == static_cast<long>(width) && bottom == static_cast<long>(height);
    // Inclusive corners, as libgxm takes them; (0,0)-(0,0) stands for "no clip" in the shadow.
    const uint32_t min = all ? 0 : static_cast<uint32_t>(left) | static_cast<uint32_t>(top) << 16;
    const uint32_t max = all ? 0 : static_cast<uint32_t>(right - 1) | static_cast<uint32_t>(bottom - 1) << 16;
    if (min == clip_min_ && max == clip_max_) return true;
    clip_min_ = min;
    clip_max_ = max;
    if (all) {
        calls::set_region_clip(context, value::kRegionClipNone, 0, 0, 0, 0);
        return true;
    }
    if (left % kTilePixels != 0 || top % kTilePixels != 0 || (right % kTilePixels != 0 && right != static_cast<long>(width)) ||
        (bottom % kTilePixels != 0 && bottom != static_cast<long>(height)))
        gaps.add(Gap::kScissorNotTileAligned);
    calls::set_region_clip(context, value::kRegionClipOutside, static_cast<uint32_t>(left), static_cast<uint32_t>(top),
                           static_cast<uint32_t>(right - 1), static_cast<uint32_t>(bottom - 1));
    return true;
}

SamplerWords sampler_words(const gpu::Sampler& sampler, const TextureShapeFacts& texture, Gaps& gaps) {
    SamplerWords words;
    // gpu_vulkan.cpp: anisotropic filtering is linear filtering.
    if (sampler.anisotropic) gaps.add(Gap::kAnisotropy);
    words.min = sampler.minLinear || sampler.anisotropic ? value::kFilterLinear : value::kFilterPoint;
    words.mag = sampler.magLinear || sampler.anisotropic ? value::kFilterLinear : value::kFilterPoint;

    // maxLod 0 is the first level only (gpu.h). A linear texture has one level.
    words.mip_count = texture.linear ? 1 : texture.levels;
    if (words.mip_count > 1) {
        if (!(sampler.maxLod > 0.0f)) {
            words.mip_count = 1;
        } else if (sampler.maxLod < static_cast<float>(words.mip_count - 1)) {
            const float whole = std::floor(sampler.maxLod);
            if (whole != sampler.maxLod) gaps.add(Gap::kMaxLod);
            words.mip_count = static_cast<uint32_t>(whole) + 1;
        }
    }
    words.mip = words.mip_count > 1 && (sampler.mipLinear || sampler.anisotropic) ? value::kMipFilterEnabled
                                                                                  : value::kMipFilterDisabled;
    Gaps axes;   // a gap of both axes is one sampler's
    words.u = address_word(sampler.address[0], texture, axes);
    words.v = address_word(sampler.address[1], texture, axes);
    for (int i = 0; i < static_cast<int>(Gap::kCount); ++i)
        if (axes.count[i] != 0) gaps.add(static_cast<Gap>(i));
    words.lod_bias = lod_bias_word(sampler.lodBias, gaps);
    return words;
}

void Bindings::programs(GxmContext* context, const void* vertex, const void* fragment) {
    if (vertex != vertex_program_) calls::set_vertex_program(context, vertex_program_ = vertex);
    if (fragment != fragment_program_) calls::set_fragment_program(context, fragment_program_ = fragment);
}

void Bindings::stream(GxmContext* context, const void* data) {
    if (data != stream_) calls::set_vertex_stream(context, 0, stream_ = data);
}

void Bindings::vertex_uniforms(GxmContext* context, const void* data) {
    if (data != vertex_uniforms_) calls::set_vertex_uniform_buffer(context, 0, vertex_uniforms_ = data);
}

void Bindings::fragment_uniforms(GxmContext* context, const void* data) {
    if (data != fragment_uniforms_) calls::set_fragment_uniform_buffer(context, 0, fragment_uniforms_ = data);
}

void Bindings::texture(GxmContext* context, uint32_t unit, uint32_t identity, const TextureWords& words,
                       const TextureShapeFacts& facts, const gpu::Sampler& sampler, Gaps& gaps) {
    Unit& bound = units_[unit];
    if (bound.identity == identity && same_bytes<sizeof sampler>(&bound.sampler, &sampler)) return;
    bound.identity = identity;
    bound.sampler = sampler;

    const SamplerWords settings = sampler_words(sampler, facts, gaps);
    TextureWords copy = words;
    calls::texture_set_filters(&copy, settings.min, settings.mag, settings.mip);
    calls::texture_set_address(&copy, settings.u, settings.v);
    calls::texture_set_lod_bias(&copy, settings.lod_bias);
    calls::texture_set_mip_count(&copy, settings.mip_count);
    calls::set_fragment_texture(context, unit, &copy);
}

bool DrawState::set_fragment_off(GxmContext* context, bool off) {
    const bool disable = off && fragment_off_allowed_;
    const uint32_t mode = disable ? value::kFragmentProgramDisabled : value::kFragmentProgramEnabled;
    if (mode != fragment_mode_) calls::set_fragment_program_enable(context, fragment_mode_ = mode);
    return disable;
}

}  // namespace jet2::gxm
