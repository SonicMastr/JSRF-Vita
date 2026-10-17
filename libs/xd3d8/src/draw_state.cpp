// The draw snapshot (spec M3b §4.3; value enums: facts §7; cull rule: facts §5 "Cull and front face"; pixel stages:
// survey §5, facts §7-§8).
#include "draw_state.h"

#include <xkrnl/log.h>
#include <xshader/combiner.h>

#include <cstring>

#include "default_state.h"
#include "render_states.h"
#include "surfaces.h"

namespace xd3d8::detail {
namespace {

// ---- pipeline values: GL enums (xemu nv2a_regs.h NV097_*_V_*; facts §7) ----

bool map_compare(DWORD v, rhi::CompareFunc& out) {
    switch (v) {
        case 0x200: out = rhi::CompareFunc::Never; return true;
        case 0x201: out = rhi::CompareFunc::Less; return true;
        case 0x202: out = rhi::CompareFunc::Equal; return true;
        case 0x203: out = rhi::CompareFunc::LessEqual; return true;
        case 0x204: out = rhi::CompareFunc::Greater; return true;
        case 0x205: out = rhi::CompareFunc::NotEqual; return true;
        case 0x206: out = rhi::CompareFunc::GreaterEqual; return true;
        case 0x207: out = rhi::CompareFunc::Always; return true;
        default: return false;
    }
}

bool map_blend_factor(DWORD v, rhi::BlendFactor& out) {
    switch (v) {
        case 0: out = rhi::BlendFactor::Zero; return true;
        case 1: out = rhi::BlendFactor::One; return true;
        case 0x300: out = rhi::BlendFactor::SrcColor; return true;
        case 0x301: out = rhi::BlendFactor::OneMinusSrcColor; return true;
        case 0x302: out = rhi::BlendFactor::SrcAlpha; return true;
        case 0x303: out = rhi::BlendFactor::OneMinusSrcAlpha; return true;
        case 0x304: out = rhi::BlendFactor::DstAlpha; return true;
        case 0x305: out = rhi::BlendFactor::OneMinusDstAlpha; return true;
        case 0x306: out = rhi::BlendFactor::DstColor; return true;
        case 0x307: out = rhi::BlendFactor::OneMinusDstColor; return true;
        case 0x308: out = rhi::BlendFactor::SrcAlphaSaturate; return true;
        default: return false;   // 0x8001.. constant colour / alpha: no rhi factor
    }
}

bool map_blend_op(DWORD v, rhi::BlendOp& out) {
    switch (v) {
        case 0x8006: out = rhi::BlendOp::Add; return true;
        case 0x800A: out = rhi::BlendOp::Subtract; return true;
        case 0x800B: out = rhi::BlendOp::ReverseSubtract; return true;
        case 0x8007: out = rhi::BlendOp::Min; return true;
        case 0x8008: out = rhi::BlendOp::Max; return true;
        default: return false;
    }
}

// Note ZERO is 0, not a 0x1E0x value; INCRSAT / DECRSAT saturate, INCR / DECR (0x8507 / 0x8508) wrap (facts §7,
// amendment 9: the shadow volumes use the saturating pair).
bool map_stencil_op(DWORD v, rhi::StencilOp& out) {
    switch (v) {
        case 0x1E00: out = rhi::StencilOp::Keep; return true;
        case 0: out = rhi::StencilOp::Zero; return true;
        case 0x1E01: out = rhi::StencilOp::Replace; return true;
        case 0x1E02: out = rhi::StencilOp::IncrementClamp; return true;
        case 0x1E03: out = rhi::StencilOp::DecrementClamp; return true;
        case 0x150A: out = rhi::StencilOp::Invert; return true;
        case 0x8507: out = rhi::StencilOp::IncrementWrap; return true;
        case 0x8508: out = rhi::StencilOp::DecrementWrap; return true;
        default: return false;
    }
}

// CULLMODE names the winding that is culled, in window coordinates with y down: 0x900 CW, 0x901 CCW (CullMode
// 0x0018EBD0 with FrontFace 0x0018EC40; facts §5). rhi keeps front_face = Clockwise, so culling Back removes
// counter-clockwise triangles and culling Front removes clockwise ones. FRONTFACE is not read: with both values CW or
// CCW it cannot change the culled winding, and the game never changes it (facts §8).
bool map_cull(DWORD v, rhi::CullMode& out) {
    switch (v) {
        case 0: out = rhi::CullMode::None; return true;
        case 0x900: out = rhi::CullMode::Front; return true;
        case 0x901: out = rhi::CullMode::Back; return true;
        default: return false;
    }
}

// COLORWRITEENABLE: A bit 24, R bit 16, G bit 8, B bit 0 (facts §5, state 67) -> rhi bit 0 R, 1 G, 2 B, 3 A.
uint8_t map_color_mask(DWORD v) {
    return uint8_t(((v >> 16) & 1) | (((v >> 8) & 1) << 1) | ((v & 1) << 2) | (((v >> 24) & 1) << 3));
}

// Reads render state `state` into `field` through `map`; on a value with no mapping, warns once and records it.
template <typename T>
void map_state(const char* name, DWORD state, bool (*map)(DWORD, T&), T& field, bool& unmapped) {
    const DWORD value = render_state(state);
    if (map(value, field)) return;
    xkrnl::warn_once(name, value, "render-state value with no rhi equivalent; draws are skipped (reason state)");
    unmapped = true;
}

// ---- pixel stages (survey §5; facts §7, §8) ----

bool map_op(DWORD op, rhi::StageOp& out) {
    switch (op) {
        case kTopSelectArg1: out = rhi::StageOp::SelectArg1; return true;
        case kTopSelectArg2: out = rhi::StageOp::SelectArg2; return true;
        case kTopModulate: out = rhi::StageOp::Modulate; return true;
        case kTopBlendTextureAlpha: out = rhi::StageOp::BlendTextureAlpha; return true;
        default: return false;
    }
}

// CURRENT on stage 0 is the diffuse colour: 0x00197EF0 maps it to combiner register v0 there (facts §7).
bool map_arg(DWORD arg, DWORD stage, rhi::StageArg& out) {
    switch (arg) {
        case kTaDiffuse: out = rhi::StageArg::Diffuse; return true;
        case kTaCurrent: out = stage == 0 ? rhi::StageArg::Diffuse : rhi::StageArg::Current; return true;
        case kTaTexture: out = rhi::StageArg::Texture; return true;
        default: return false;   // TFACTOR, SPECULAR, TEMP, and any value with a modifier bit
    }
}

bool uses_arg1(rhi::StageOp op) {
    return op == rhi::StageOp::SelectArg1 || op == rhi::StageOp::Modulate || op == rhi::StageOp::BlendTextureAlpha;
}
bool uses_arg2(rhi::StageOp op) {
    return op == rhi::StageOp::SelectArg2 || op == rhi::StageOp::Modulate || op == rhi::StageOp::BlendTextureAlpha;
}

// Whether one colour or alpha operation reads its stage's texture: a used argument is TEXTURE, or the op is
// BLENDTEXTUREALPHA (which blends by the texture's alpha). The same rule as rhi's program_reads_texture, which the
// backends and rhi::validate use to decide whether a draw must bind the stage's texture.
bool operation_uses_texture(rhi::StageOp op, rhi::StageArg arg1, rhi::StageArg arg2) {
    if (op == rhi::StageOp::Disable) return false;
    if (op == rhi::StageOp::BlendTextureAlpha) return true;
    return (uses_arg1(op) && arg1 == rhi::StageArg::Texture) || (uses_arg2(op) && arg2 == rhi::StageArg::Texture);
}

// One colour or alpha operation of stage `stage`, keyed as rhi expresses it. Returns true when the operation passes
// CURRENT through instead of computing: either it reads TEXTURE and the stage has no texture (below), or it is an alpha
// op of DISABLE under an enabled colour op (D3D leaves that undefined; the alpha passes through).
//
// "TEXTURE without a texture": 0x00197EF0 returns -1 for a TEXTURE argument when Textures[stage] (0x0019BC78 + 4 *
// stage) is NULL. The combiner builder 0x00197F90 runs the colour op and the alpha op of a stage separately (the alpha
// pass loads ALPHAOP and ALPHAARG0-2 from stage + 0x40..0x4C at 0x001983A2 and jumps back to the dispatch at
// 0x00198030), and after each one tests the op's own result for 0xFF000000 (0x0019835E-0x00198388) and then passes
// CURRENT through. So the rule is per operation: only the op whose used arguments hit the missing texture becomes
// CURRENT, and the other op still computes. CURRENT is DIFFUSE on stage 0 (facts §7).
//
// An op or used argument rhi cannot express warns once and becomes MODULATE(TEXTURE, CURRENT) (spec §4.3), which in
// turn passes through when the stage has no texture.
bool key_operation(DWORD stage, bool has_texture, DWORD op, DWORD arg1, DWORD arg2, rhi::StageOp& kop,
                   rhi::StageArg& karg1, rhi::StageArg& karg2) {
    const rhi::StageArg current = stage == 0 ? rhi::StageArg::Diffuse : rhi::StageArg::Current;
    if (op == kTopDisable) {
        kop = rhi::StageOp::SelectArg1;
        karg1 = current;
        return true;
    }
    bool ok = map_op(op, kop);
    if (ok && uses_arg1(kop)) ok = map_arg(arg1, stage, karg1);
    if (ok && uses_arg2(kop)) ok = map_arg(arg2, stage, karg2);
    if (!ok) {
        xkrnl::warn_once("pixel_key", op | (arg1 << 8) | (arg2 << 16),
                         "unsupported texture-stage op or argument (value = op | arg1 << 8 | arg2 << 16); drawn as "
                         "MODULATE(TEXTURE, CURRENT)");
        kop = rhi::StageOp::Modulate;
        karg1 = rhi::StageArg::Texture;
        karg2 = current;
    }
    if (has_texture || !operation_uses_texture(kop, karg1, karg2)) return false;
    kop = rhi::StageOp::SelectArg1;
    karg1 = current;
    karg2 = rhi::StageArg::Current;   // an unused argument: keep the key canonical
    return true;
}

// What a stage that passes CURRENT through outputs on stage 0: the diffuse colour, for colour and alpha.
rhi::StageKey diffuse_only() {
    rhi::StageKey s;
    s.color_op = rhi::StageOp::SelectArg1;
    s.color_arg1 = rhi::StageArg::Diffuse;
    s.alpha_op = rhi::StageOp::SelectArg1;
    s.alpha_arg1 = rhi::StageArg::Diffuse;
    return s;
}

// ---- samplers (facts §7 D3DTEXF, D3DTADDRESS) ----

rhi::Filter map_filter(DWORD v, const char* name) {
    if (v == kTexfLinear) return rhi::Filter::Linear;
    if (v == kTexfPoint || v == kTexfNone) return rhi::Filter::Point;
    xkrnl::warn_once(name, v, "texture filter drawn as LINEAR (anisotropic, quincunx and Gaussian are approximated)");
    return rhi::Filter::Linear;
}

rhi::AddressMode map_address(DWORD v, const char* name) {
    switch (v) {
        case kTaddressWrap: return rhi::AddressMode::Wrap;
        case kTaddressMirror: return rhi::AddressMode::Mirror;
        case kTaddressClamp:
        case kTaddressClampToEdge: return rhi::AddressMode::Clamp;
        default:
            xkrnl::warn_once(name, v, "texture address mode drawn as CLAMP (BORDER) or WRAP (unknown)");
            return v == kTaddressBorder ? rhi::AddressMode::Clamp : rhi::AddressMode::Wrap;
    }
}

}  // namespace

rhi::PipelineState pipeline_state(const Device&, bool* unmapped_out) {
    rhi::PipelineState p;
    bool unmapped = false;
    p.blend_enable = render_state(kRsAlphaBlendEnable) != 0;
    map_state("render state SRCBLEND", kRsSrcBlend, map_blend_factor, p.src, unmapped);
    map_state("render state DESTBLEND", kRsDestBlend, map_blend_factor, p.dst, unmapped);
    map_state("render state BLENDOP", kRsBlendOp, map_blend_op, p.blend_op, unmapped);
    p.color_write_mask = map_color_mask(render_state(kRsColorWriteEnable));
    // ZENABLE: 0 off, 1 Z buffer, 2 W buffer (D3DZB_USEW), which is drawn as a Z buffer.
    const DWORD zenable = render_state(kRsZEnable);
    if (zenable == 2) xkrnl::warn_once("render state ZENABLE", zenable, "W-buffering is drawn as Z-buffering");
    p.depth_enable = zenable != 0;
    map_state("render state ZFUNC", kRsZFunc, map_compare, p.depth_func, unmapped);
    p.depth_write = p.depth_enable && render_state(kRsZWriteEnable) != 0;   // D3D writes depth only while testing it
    p.stencil.enable = render_state(kRsStencilEnable) != 0;
    map_state("render state STENCILFUNC", kRsStencilFunc, map_compare, p.stencil.func, unmapped);
    // The D24S8 stencil has 8 bits, so only the low byte of the reference and the masks matters.
    p.stencil.ref = uint8_t(render_state(kRsStencilRef));
    p.stencil.read_mask = uint8_t(render_state(kRsStencilMask));
    p.stencil.write_mask = uint8_t(render_state(kRsStencilWriteMask));
    map_state("render state STENCILFAIL", kRsStencilFail, map_stencil_op, p.stencil.fail, unmapped);
    map_state("render state STENCILZFAIL", kRsStencilZFail, map_stencil_op, p.stencil.depth_fail, unmapped);
    map_state("render state STENCILPASS", kRsStencilPass, map_stencil_op, p.stencil.pass, unmapped);
    map_state("render state CULLMODE", kRsCullMode, map_cull, p.cull, unmapped);
    p.front_face = rhi::FrontFace::Clockwise;
    if (unmapped_out) *unmapped_out = unmapped;
    return p;
}

bool pixel_key(const Device& d, rhi::ProgramKey& key) {
    key.alpha_test = rhi::CompareFunc::Always;   // Always = alpha test off
    if (render_state(kRsAlphaTestEnable) != 0) {
        const DWORD func = render_state(kRsAlphaFunc);
        if (!map_compare(func, key.alpha_test)) {
            xkrnl::warn_once("render state ALPHAFUNC", func, "unknown alpha-test function; alpha test off");
            key.alpha_test = rhi::CompareFunc::Always;
        }
    }
    key.stages[0] = rhi::StageKey{};
    key.stages[1] = rhi::StageKey{};

    if (d.state.pixel_shader != 0) {
        // Spec M5-D1: the register combiners. A stage samples its texture for PROJECT2D, PROJECT3D and BUMPENVMAP when
        // one is bound; an unbound one reads the backend's white texel. Other modes run as NONE, said once.
        key.combiners = true;
        key.combiner_textures = 0;
        namespace cmb = xshader::combiner;
        const DWORD modes = render_state(kRsPsTextureModes);
        for (int stage = 0; stage < 4; ++stage) {
            const uint32_t mode = cmb::texture_mode(modes, stage);
            const bool samples =
                mode == cmb::kModeProject2D || mode == cmb::kModeProject3D || mode == cmb::kModeBumpEnvMap;
            const bool handled = samples || mode == cmb::kModeNone || mode == cmb::kModePassThru;
            if (!handled) xkrnl::warn_once("pixel shader texture mode", mode, "not emulated; the stage reads (0,0,0,1)");
            if (samples && d.state.textures[stage]) key.combiner_textures |= uint8_t(1u << stage);
        }
        return true;
    }

    for (DWORD stage = 0; stage < kStages; ++stage) {
        const DWORD color_op = stage_state(stage, kTssColorOp);
        if (color_op == kTopDisable) break;   // the combiner builder 0x00197F90 stops at the first DISABLE (0x001983E9)
        rhi::StageKey s;
        const bool has_texture = d.state.textures[stage] != nullptr;
        const bool color_passes =
            key_operation(stage, has_texture, color_op, stage_state(stage, kTssColorArg1),
                          stage_state(stage, kTssColorArg2), s.color_op, s.color_arg1, s.color_arg2);
        const bool alpha_passes =
            key_operation(stage, has_texture, stage_state(stage, kTssAlphaOp), stage_state(stage, kTssAlphaArg1),
                          stage_state(stage, kTssAlphaArg2), s.alpha_op, s.alpha_arg1, s.alpha_arg2);
        // A stage whose two operations both pass CURRENT through changes nothing and is dropped; a stage with one
        // computing operation stays (see key_operation).
        if (color_passes && alpha_passes) continue;
        if (stage >= 2) {
            // rhi keys two stages, and stage n keeps D3D stage n's texture slot and coordinates. After the
            // pass-through rule this game never has an active stage past 1 (facts §8).
            xkrnl::warn_once("pixel_key", stage, "an active texture stage past stage 1 is dropped");
            continue;
        }
        key.stages[stage] = s;
    }
    // A stage 0 that passed through (or a chain that ended at stage 0) outputs CURRENT, which on stage 0 is DIFFUSE. A
    // pass-through stage 1 stays Disable, which ends the chain.
    if (key.stages[0].color_op == rhi::StageOp::Disable) key.stages[0] = diffuse_only();
    return true;
}

// A float stage state, stored as its bits.
float stage_float(DWORD stage, DWORD state) {
    const DWORD bits = stage_state(stage, state);
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

xshader::combiner::Config combiner_config(const Device&) {
    uint32_t words[57];
    for (DWORD i = 0; i < 57; ++i) words[i] = render_state(i);
    xshader::combiner::Config c = xshader::combiner::from_definition_words(words, render_state(kRsPsTextureModes));
    for (DWORD stage = 0; stage < 4; ++stage) {
        // Config::bump is (M00, M01, M10, M11); the slots hold them as 00, 01, 11, 10 (render_states.h).
        c.bump[stage][0] = stage_float(stage, kTssBumpEnvMat00);
        c.bump[stage][1] = stage_float(stage, kTssBumpEnvMat01);
        c.bump[stage][2] = stage_float(stage, kTssBumpEnvMat10);
        c.bump[stage][3] = stage_float(stage, kTssBumpEnvMat11);
    }
    c.specular_enable = render_state(kRsSpecularEnable) != 0;
    c.fog_color = xshader::combiner::from_d3dcolor(render_state(kRsFogColor));
    if (render_state(kRsFogEnable) != 0)
        xkrnl::warn_once("render state FOGENABLE", render_state(kRsFogEnable),
                         "fog under a pixel shader is not drawn (spec M5-D4)");
    return c;
}

rhi::CombinerUniforms combiner_uniforms(const Device& d) {
    const xshader::combiner::Config c = combiner_config(d);
    const auto put = [](float out[4], const xshader::combiner::Vec4& v) {
        out[0] = v.r;
        out[1] = v.g;
        out[2] = v.b;
        out[3] = v.a;
    };
    rhi::CombinerUniforms u;
    for (int i = 0; i < 8; ++i) {
        u.rgb_inputs[i] = c.rgb_inputs[i];
        u.rgb_outputs[i] = c.rgb_outputs[i];
        u.alpha_inputs[i] = c.alpha_inputs[i];
        u.alpha_outputs[i] = c.alpha_outputs[i];
        put(u.c0[i], c.c0[i]);
        put(u.c1[i], c.c1[i]);
    }
    put(u.final_c0, c.final_c0);
    put(u.final_c1, c.final_c1);
    put(u.fog_color, c.fog_color);
    u.final_abcd = c.final_abcd;
    u.final_efg = c.final_efg;
    u.stage_count = c.stage_count;
    u.flags = (c.mux_msb ? rhi::kCombinerMuxMsb : 0u) | (c.unique_c0 ? rhi::kCombinerUniqueC0 : 0u) |
              (c.unique_c1 ? rhi::kCombinerUniqueC1 : 0u) | (c.specular_enable ? rhi::kCombinerSpecular : 0u) |
              (c.input_texture & 0x00FF0000u);   // PSInputTexture: stage 2's input in bits 16-19, stage 3's in 20-23
    for (int stage = 0; stage < 4; ++stage) {
        u.texture_modes[stage] = xshader::combiner::texture_mode(c.texture_modes, stage);
        for (int k = 0; k < 4; ++k) u.bump[stage][k] = c.bump[stage][k];
    }
    return u;
}

rhi::PixelUniforms pixel_uniforms(const Device&) {
    rhi::PixelUniforms u;
    u.alpha_ref = float(render_state(kRsAlphaRef) & 0xFF) / 255.0f;
    return u;
}

rhi::Sampler sampler(const Device&, int stage) {
    const DWORD n = DWORD(stage);
    rhi::Sampler s;
    s.mag = map_filter(stage_state(n, kTssMagFilter), "sampler MAGFILTER");
    s.min = map_filter(stage_state(n, kTssMinFilter), "sampler MINFILTER");
    const DWORD mip = stage_state(n, kTssMipFilter);
    s.mipmaps = mip != kTexfNone;   // MIPFILTER NONE samples level 0 only (facts §8: stage 1's default)
    s.mip = mip == kTexfPoint ? rhi::Filter::Point : rhi::Filter::Linear;
    s.u = map_address(stage_state(n, kTssAddressU), "sampler ADDRESSU");
    s.v = map_address(stage_state(n, kTssAddressV), "sampler ADDRESSV");
    const DWORD bias_bits = stage_state(n, kTssMipMapLodBias);   // a float stored as its bits (-0.8 = 0xBF4CCCCD)
    std::memcpy(&s.lod_bias, &bias_bits, sizeof s.lod_bias);
    return s;
}

DrawStateCache& begin_draw_snapshot(Device& d) {
    const bool has_texture[4] = {d.state.textures[0] != nullptr, d.state.textures[1] != nullptr,
                                 d.state.textures[2] != nullptr, d.state.textures[3] != nullptr};
    d.draw_cache.same_inputs(shadows().bytes(kSnapshotBegin, DWORD(kSnapshotBytes)),
                             snapshot_host_inputs(d.state.pixel_shader != 0, has_texture));
    return d.draw_cache;
}

const rhi::PipelineState& cached_pipeline_state(const Device& d, DrawStateCache& cache, bool& unmapped) {
    if (!cache.has_pipeline) {
        cache.pipeline = pipeline_state(d, &cache.pipeline_unmapped);
        cache.has_pipeline = true;
    }
    unmapped = cache.pipeline_unmapped;
    return cache.pipeline;
}

void cached_pixel_half(const Device& d, DrawStateCache& cache, rhi::DrawCall& call) {
    if (!cache.has_pixel) {
        cache.pixel_key = rhi::ProgramKey{};
        pixel_key(d, cache.pixel_key);
        cache.pixel_uniforms = pixel_uniforms(d);
        if (cache.pixel_key.combiners) cache.combiner = combiner_uniforms(d);   // spec M5-D1
        cache.has_pixel = true;
    }
    call.program = cache.pixel_key;
    call.pixel_uniforms = cache.pixel_uniforms;
    if (cache.pixel_key.combiners) call.combiner = cache.combiner;
}

const rhi::Sampler& cached_sampler(const Device& d, DrawStateCache& cache, int stage) {
    const uint8_t bit = uint8_t(1u << stage);
    if ((cache.has_sampler & bit) == 0) {
        cache.samplers[stage] = sampler(d, stage);
        cache.has_sampler |= bit;
    }
    return cache.samplers[stage];
}

void target_size(const Device& d, float& width, float& height) {
    DWORD w = d.params.BackBufferWidth, h = d.params.BackBufferHeight;
    if (d.render_target) surface_extent(*d.render_target, w, h);
    width = float(w);
    height = float(h);
}

rhi::Viewport viewport(const Device& d) {
    const D3DVIEWPORT8& v = d.state.viewport;
    rhi::Viewport r;
    // + 0.53125: the screen-space offset, so fixed-function draws line up with the pre-transformed ones (ruling R7).
    r.x = float(v.X) + kScreenSpaceOffset;
    r.y = float(v.Y) + kScreenSpaceOffset;
    r.width = float(v.Width);
    r.height = float(v.Height);
    r.min_z = v.MinZ;
    r.max_z = v.MaxZ;
    return r;
}

}  // namespace xd3d8::detail
