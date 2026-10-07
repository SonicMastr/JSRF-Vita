// The rhi state of a draw, from what the game reads back (spec M3b §4.3 "Snapshot at each draw"; facts §5, §7, §8).
#include <doctest/doctest.h>

#include <cstring>
#include <utility>

#include "d3d_fixture.h"
#include "draw_state.h"

using namespace xd3d8;

namespace {

// Render-state numbers (facts §5).
constexpr uint32_t kZFunc = 57, kAlphaFunc = 58, kAlphaBlendEnable = 59, kAlphaTestEnable = 60, kAlphaRef = 61,
                   kSrcBlend = 62, kDestBlend = 63, kZWriteEnable = 64, kColorWriteEnable = 67, kStencilZFail = 68,
                   kStencilPass = 69, kStencilFunc = 70, kStencilRef = 71, kStencilMask = 72, kStencilWriteMask = 73,
                   kBlendOp = 74;
// Texture-stage states (facts §7).
constexpr uint32_t kAddressU = 0, kAddressV = 1, kMagFilter = 3, kMinFilter = 4, kMipFilter = 5, kLodBias = 6,
                   kColorOp = 12, kColorArg1 = 14, kColorArg2 = 15, kAlphaOp = 16, kAlphaArg1 = 18, kAlphaArg2 = 19;
// D3DTOP and D3DTA (facts §7).
constexpr uint32_t kSelectArg1 = 2, kSelectArg2 = 3, kModulate = 4, kAdd = 7, kBlendTextureAlpha = 14;
constexpr uint32_t kDiffuse = 0, kCurrent = 1, kTexture = 2;

void set_stage(D3dFixture& f, uint32_t stage, uint32_t color_op, uint32_t c1, uint32_t c2, uint32_t alpha_op,
               uint32_t a1, uint32_t a2) {
    f.set_stage_state(stage, kColorOp, color_op);
    f.set_stage_state(stage, kColorArg1, c1);
    f.set_stage_state(stage, kColorArg2, c2);
    f.set_stage_state(stage, kAlphaOp, alpha_op);
    f.set_stage_state(stage, kAlphaArg1, a1);
    f.set_stage_state(stage, kAlphaArg2, a2);
}

// A DXT1 texture bound to `stage` (the logos' format, survey §2.1). Only its presence matters to the pixel key.
void bind_texture(uint32_t stage) {
    D3DTexture* tex = nullptr;
    REQUIRE(D3DDevice_CreateTexture(64, 64, 1, 0, 0x0C, 0, out(tex)) == kS_OK);
    D3DDevice_SetTexture(stage, gp(tex));
    D3DResource_Release(resource(tex));   // the stage's internal reference keeps it
}

void check_stage(const rhi::StageKey& s, rhi::StageOp cop, rhi::StageArg c1, rhi::StageArg c2, rhi::StageOp aop,
                 rhi::StageArg a1, rhi::StageArg a2) {
    CHECK(s.color_op == cop);
    CHECK(s.color_arg1 == c1);
    CHECK(s.color_arg2 == c2);
    CHECK(s.alpha_op == aop);
    CHECK(s.alpha_arg1 == a1);
    CHECK(s.alpha_arg2 == a2);
}

using rhi::StageArg;
using rhi::StageOp;

}  // namespace

TEST_CASE("pipeline_state of the default state") {
    D3dFixture f;
    create_jsrf_device();
    bool unmapped = true;
    const rhi::PipelineState p = detail::pipeline_state(detail::device(), &unmapped);
    CHECK_FALSE(unmapped);
    CHECK_FALSE(p.blend_enable);
    CHECK(p.src == rhi::BlendFactor::One);
    CHECK(p.dst == rhi::BlendFactor::Zero);
    CHECK(p.blend_op == rhi::BlendOp::Add);
    CHECK(p.color_write_mask == 0xF);
    CHECK(p.depth_enable);                              // ZENABLE 1: the device has an auto depth surface
    CHECK(p.depth_func == rhi::CompareFunc::LessEqual);
    CHECK(p.depth_write);
    CHECK_FALSE(p.stencil.enable);
    CHECK(p.stencil.func == rhi::CompareFunc::Always);
    CHECK(p.stencil.read_mask == 0xFF);
    CHECK(p.stencil.write_mask == 0xFF);
    CHECK(p.stencil.fail == rhi::StencilOp::Keep);
    CHECK(p.stencil.depth_fail == rhi::StencilOp::Keep);
    CHECK(p.stencil.pass == rhi::StencilOp::Keep);
    CHECK(p.cull == rhi::CullMode::Back);               // CULLMODE 0x901 CCW culls counter-clockwise triangles
    CHECK(p.front_face == rhi::FrontFace::Clockwise);
}

TEST_CASE("pipeline_state maps every GL-valued compare, blend, blend-op and stencil-op value (facts §7)") {
    D3dFixture f;
    create_jsrf_device();
    const detail::Device& d = detail::device();
    const std::pair<uint32_t, rhi::CompareFunc> compares[] = {
        {0x200, rhi::CompareFunc::Never}, {0x201, rhi::CompareFunc::Less}, {0x202, rhi::CompareFunc::Equal},
        {0x203, rhi::CompareFunc::LessEqual}, {0x204, rhi::CompareFunc::Greater}, {0x205, rhi::CompareFunc::NotEqual},
        {0x206, rhi::CompareFunc::GreaterEqual}, {0x207, rhi::CompareFunc::Always}};
    for (const auto& [value, func] : compares) {
        f.set_render_state(kZFunc, value);
        f.set_render_state(kStencilFunc, value);
        CHECK(detail::pipeline_state(d).depth_func == func);
        CHECK(detail::pipeline_state(d).stencil.func == func);
    }
    const std::pair<uint32_t, rhi::BlendFactor> factors[] = {
        {0, rhi::BlendFactor::Zero}, {1, rhi::BlendFactor::One}, {0x300, rhi::BlendFactor::SrcColor},
        {0x301, rhi::BlendFactor::OneMinusSrcColor}, {0x302, rhi::BlendFactor::SrcAlpha},
        {0x303, rhi::BlendFactor::OneMinusSrcAlpha}, {0x304, rhi::BlendFactor::DstAlpha},
        {0x305, rhi::BlendFactor::OneMinusDstAlpha}, {0x306, rhi::BlendFactor::DstColor},
        {0x307, rhi::BlendFactor::OneMinusDstColor}, {0x308, rhi::BlendFactor::SrcAlphaSaturate}};
    for (const auto& [value, factor] : factors) {
        f.set_render_state(kSrcBlend, value);
        f.set_render_state(kDestBlend, value);
        CHECK(detail::pipeline_state(d).src == factor);
        CHECK(detail::pipeline_state(d).dst == factor);
    }
    const std::pair<uint32_t, rhi::BlendOp> ops[] = {{0x8006, rhi::BlendOp::Add}, {0x800A, rhi::BlendOp::Subtract},
                                                     {0x800B, rhi::BlendOp::ReverseSubtract},
                                                     {0x8007, rhi::BlendOp::Min}, {0x8008, rhi::BlendOp::Max}};
    for (const auto& [value, op] : ops) {
        f.set_render_state(kBlendOp, value);
        CHECK(detail::pipeline_state(d).blend_op == op);
    }
    const std::pair<uint32_t, rhi::StencilOp> stencil_ops[] = {
        {0x1E00, rhi::StencilOp::Keep}, {0, rhi::StencilOp::Zero}, {0x1E01, rhi::StencilOp::Replace},
        {0x1E02, rhi::StencilOp::IncrementClamp}, {0x1E03, rhi::StencilOp::DecrementClamp},
        {0x150A, rhi::StencilOp::Invert}, {0x8507, rhi::StencilOp::IncrementWrap},
        {0x8508, rhi::StencilOp::DecrementWrap}};
    for (const auto& [value, op] : stencil_ops) {
        f.set_render_state(kStencilPass, value);
        f.set_render_state(kStencilZFail, value);
        D3DDevice_SetRenderState_StencilFail(value);
        const rhi::StencilState s = detail::pipeline_state(d).stencil;
        CHECK(s.pass == op);
        CHECK(s.depth_fail == op);
        CHECK(s.fail == op);
    }
}

TEST_CASE("pipeline_state for the logo and shadow-volume state sets (survey §4, facts §8)") {
    D3dFixture f;
    create_jsrf_device();
    const detail::Device& d = detail::device();
    // RS 1, logos and warning: SRCALPHA / INVSRCALPHA blending.
    f.set_render_state(kAlphaBlendEnable, 1);
    f.set_render_state(kSrcBlend, 0x302);
    f.set_render_state(kDestBlend, 0x303);
    rhi::PipelineState p = detail::pipeline_state(d);
    CHECK(p.blend_enable);
    CHECK(p.src == rhi::BlendFactor::SrcAlpha);
    CHECK(p.dst == rhi::BlendFactor::OneMinusSrcAlpha);
    // Shadow volume pass 1: ZERO/ONE blend, no Z writes, GEQUAL, stencil INCRSAT, cull CW.
    f.set_render_state(kSrcBlend, 0);
    f.set_render_state(kDestBlend, 1);
    f.set_render_state(kZWriteEnable, 0);
    f.set_render_state(kZFunc, 0x206);
    D3DDevice_SetRenderState_StencilEnable(1);
    f.set_render_state(kStencilPass, 0x1E02);
    f.set_render_state(kStencilRef, 1);
    f.set_render_state(kStencilMask, 0x1FF);       // only the low 8 bits reach the D24S8 stencil
    f.set_render_state(kStencilWriteMask, 0x0F);
    D3DDevice_SetRenderState_CullMode(0x900);
    p = detail::pipeline_state(d);
    CHECK(p.src == rhi::BlendFactor::Zero);
    CHECK(p.dst == rhi::BlendFactor::One);
    CHECK_FALSE(p.depth_write);
    CHECK(p.depth_func == rhi::CompareFunc::GreaterEqual);
    CHECK(p.stencil.enable);
    CHECK(p.stencil.pass == rhi::StencilOp::IncrementClamp);
    CHECK(p.stencil.ref == 1);
    CHECK(p.stencil.read_mask == 0xFF);
    CHECK(p.stencil.write_mask == 0x0F);
    CHECK(p.cull == rhi::CullMode::Front);         // CULLMODE 0x900 CW culls clockwise triangles
    D3DDevice_SetRenderState_CullMode(0);
    CHECK(detail::pipeline_state(d).cull == rhi::CullMode::None);
    // ZENABLE 0: no depth test and no depth writes, whatever ZWRITEENABLE says.
    D3DDevice_SetRenderState_ZEnable(0);
    f.set_render_state(kZWriteEnable, 1);
    CHECK_FALSE(detail::pipeline_state(d).depth_enable);
    CHECK_FALSE(detail::pipeline_state(d).depth_write);
}

TEST_CASE("COLORWRITEENABLE bits (A 24, R 16, G 8, B 0) become the rhi mask (R 0, G 1, B 2, A 3)") {
    D3dFixture f;
    create_jsrf_device();
    f.set_render_state(kColorWriteEnable, 0x00010001);   // red and blue
    CHECK(detail::pipeline_state(detail::device()).color_write_mask == 0x5);
    f.set_render_state(kColorWriteEnable, 0x01000000);   // alpha
    CHECK(detail::pipeline_state(detail::device()).color_write_mask == 0x8);
    f.set_render_state(kColorWriteEnable, 0);
    CHECK(detail::pipeline_state(detail::device()).color_write_mask == 0);
}

TEST_CASE("a render-state value with no rhi equivalent is reported and warned once") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    f.set_render_state(kSrcBlend, 0x8001);   // D3DBLEND_CONSTANTCOLOR: no rhi factor
    bool unmapped = false;
    detail::pipeline_state(detail::device(), &unmapped);
    CHECK(unmapped);
    detail::pipeline_state(detail::device(), &unmapped);
    CHECK(count_log_lines_starting_with("render state SRCBLEND") == 1);
}

TEST_CASE("pixel_key, logos: stage 0 MODULATE(TEXTURE, DIFFUSE) with a texture; stages 1-3 pass through") {
    D3dFixture f;
    create_jsrf_device();
    set_stage(f, 0, kModulate, kTexture, kDiffuse, kModulate, kTexture, kDiffuse);
    for (uint32_t s = 1; s < 4; ++s) set_stage(f, s, kModulate, kTexture, kCurrent, kModulate, kTexture, kCurrent);
    bind_texture(0);
    f.set_render_state(kAlphaTestEnable, 1);
    f.set_render_state(kAlphaFunc, 0x204);   // GREATER
    rhi::ProgramKey key;
    CHECK(detail::pixel_key(detail::device(), key));
    check_stage(key.stages[0], StageOp::Modulate, StageArg::Texture, StageArg::Diffuse, StageOp::Modulate,
                StageArg::Texture, StageArg::Diffuse);
    CHECK(key.stages[1].color_op == StageOp::Disable);
    CHECK(key.alpha_test == rhi::CompareFunc::Greater);
}

TEST_CASE("pixel_key, fade quad: TEXTURE with no texture bound passes CURRENT (= DIFFUSE on stage 0) through") {
    D3dFixture f;
    create_jsrf_device();
    set_stage(f, 0, kModulate, kTexture, kDiffuse, kModulate, kTexture, kDiffuse);
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    check_stage(key.stages[0], StageOp::SelectArg1, StageArg::Diffuse, StageArg::Current, StageOp::SelectArg1,
                StageArg::Diffuse, StageArg::Current);
    CHECK(key.stages[1].color_op == StageOp::Disable);
    CHECK(key.alpha_test == rhi::CompareFunc::Always);   // ALPHATESTENABLE 0
}

TEST_CASE("pixel_key, title: stage 1 BLENDTEXTUREALPHA (14) over a textured stage 0; CURRENT on stage 0 is DIFFUSE") {
    D3dFixture f;
    create_jsrf_device();
    set_stage(f, 0, kModulate, kTexture, kCurrent, kSelectArg2, kTexture, kCurrent);
    set_stage(f, 1, kBlendTextureAlpha, kTexture, kCurrent, kSelectArg1, kTexture, kCurrent);
    bind_texture(0);
    bind_texture(1);
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    check_stage(key.stages[0], StageOp::Modulate, StageArg::Texture, StageArg::Diffuse, StageOp::SelectArg2,
                StageArg::Texture, StageArg::Diffuse);
    check_stage(key.stages[1], StageOp::BlendTextureAlpha, StageArg::Texture, StageArg::Current, StageOp::SelectArg1,
                StageArg::Texture, StageArg::Current);
    CHECK(rhi::program_reads_texture(key, 0));
    CHECK(rhi::program_reads_texture(key, 1));
}

TEST_CASE("pixel_key: pass-through is per operation (0x00197F90 tests the 0xFF000000 word of each op): colour computes, alpha passes") {
    D3dFixture f;
    create_jsrf_device();
    // Stage 0 is textured. Stage 1 has no texture: its colour op SELECTARG1(DIFFUSE) reads no texture and still
    // computes, while its alpha op MODULATE(TEXTURE, CURRENT) hits the unbound texture and passes CURRENT through.
    set_stage(f, 0, kModulate, kTexture, kDiffuse, kModulate, kTexture, kDiffuse);
    set_stage(f, 1, kSelectArg1, kDiffuse, kCurrent, kModulate, kTexture, kCurrent);
    bind_texture(0);
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    check_stage(key.stages[1], StageOp::SelectArg1, StageArg::Diffuse, StageArg::Current, StageOp::SelectArg1,
                StageArg::Current, StageArg::Current);
    CHECK_FALSE(rhi::program_reads_texture(key, 1));
    CHECK_FALSE(rhi::program_reads_texture(key, 1));   // so a draw binds no texture to stage 1 and rhi::validate agrees
    CHECK(rhi::program_reads_texture(key, 0));
}

TEST_CASE("pixel_key: pass-through is per operation: colour passes, alpha computes") {
    D3dFixture f;
    create_jsrf_device();
    set_stage(f, 0, kModulate, kTexture, kDiffuse, kModulate, kTexture, kDiffuse);
    set_stage(f, 1, kModulate, kTexture, kCurrent, kSelectArg1, kDiffuse, kCurrent);
    bind_texture(0);
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    check_stage(key.stages[1], StageOp::SelectArg1, StageArg::Current, StageArg::Current, StageOp::SelectArg1,
                StageArg::Diffuse, StageArg::Current);
    CHECK_FALSE(rhi::program_reads_texture(key, 1));
}

TEST_CASE("pixel_key: a stage whose operations both pass through is dropped, and stage 0's partial pass keeps it") {
    D3dFixture f;
    create_jsrf_device();
    set_stage(f, 0, kModulate, kTexture, kDiffuse, kModulate, kTexture, kDiffuse);
    set_stage(f, 1, kModulate, kTexture, kCurrent, kModulate, kTexture, kCurrent);
    bind_texture(0);   // stage 1 has none: both of its ops pass CURRENT through
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    CHECK(key.stages[0].color_op == StageOp::Modulate);
    CHECK(key.stages[1].color_op == StageOp::Disable);
    // Stage 0 without a texture: colour SELECTARG1(DIFFUSE) computes, alpha MODULATE(TEXTURE, DIFFUSE) passes DIFFUSE.
    set_stage(f, 0, kSelectArg1, kDiffuse, kCurrent, kModulate, kTexture, kDiffuse);
    D3DDevice_SetTexture(0, nullptr);
    detail::pixel_key(detail::device(), key);
    check_stage(key.stages[0], StageOp::SelectArg1, StageArg::Diffuse, StageArg::Current, StageOp::SelectArg1,
                StageArg::Diffuse, StageArg::Current);
}

TEST_CASE("pixel_key: an untextured stage 0 keeps stage 1 at index 1, so stage 1 keeps its texture slot") {
    D3dFixture f;
    create_jsrf_device();
    set_stage(f, 0, kModulate, kTexture, kDiffuse, kModulate, kTexture, kDiffuse);
    set_stage(f, 1, kModulate, kTexture, kCurrent, kModulate, kTexture, kCurrent);
    bind_texture(1);
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    CHECK(key.stages[0].color_op == StageOp::SelectArg1);
    CHECK(key.stages[0].color_arg1 == StageArg::Diffuse);
    CHECK_FALSE(rhi::program_reads_texture(key, 0));
    CHECK(key.stages[1].color_op == StageOp::Modulate);
    CHECK(rhi::program_reads_texture(key, 1));
}

TEST_CASE("pixel_key: an active stage past stage 1 warns once and is dropped") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    for (uint32_t s = 0; s < 3; ++s) {
        set_stage(f, s, kModulate, kTexture, kCurrent, kModulate, kTexture, kCurrent);
        bind_texture(s);
    }
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    detail::pixel_key(detail::device(), key);
    CHECK(key.stages[0].color_op == StageOp::Modulate);
    CHECK(key.stages[1].color_op == StageOp::Modulate);
    CHECK(count_log_lines_starting_with("pixel_key: an active texture stage past stage 1") == 1);
}

TEST_CASE("pixel_key: an unsupported op warns once and the stage becomes MODULATE(TEXTURE, CURRENT)") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    set_stage(f, 0, kAdd, kTexture, kDiffuse, kModulate, kTexture, kDiffuse);   // D3DTOP_ADD (7)
    bind_texture(0);
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    check_stage(key.stages[0], StageOp::Modulate, StageArg::Texture, StageArg::Diffuse, StageOp::Modulate,
                StageArg::Texture, StageArg::Diffuse);
    CHECK(count_log_lines_starting_with("pixel_key: unsupported") == 1);
}

// A pixel-shader definition (D3DPIXELSHADERDEF, 0xF0 bytes) with `stages` general combiners, four PROJECT2D texture
// stages, MUX_MSB and per-stage constants, and the given stage-0 RGB input and output words.
struct Definition {
    uint8_t bytes[0xF0] = {};
    void set(uint32_t offset, uint32_t value) { std::memcpy(bytes + offset, &value, 4); }
};
Definition combiner_definition(uint32_t stages) {
    Definition d;
    d.set(0x88, 0xC4C80000);              // PSRGBInputs[0]: V0 * T0
    d.set(0xB4, 0x000000C0);              // PSRGBOutputs[0]: AB -> R0
    d.set(0xD4, 0x00011100 | stages);     // PSCombinerCount: MUX_MSB | UNIQUE_C0 | UNIQUE_C1
    d.set(0xD8, 0x8421);                  // PSTextureModes: four PROJECT2D stages
    return d;
}

TEST_CASE("pixel_key: a pixel shader selects the register combiners, with the stages that sample (spec M5-D1)") {
    D3dFixture f;
    create_jsrf_device();
    Definition def = combiner_definition(1);
    DWORD ps = 0;
    REQUIRE(D3DDevice_CreatePixelShader(g_as<BYTE>(def.bytes), g(&ps)) == kS_OK);
    D3DDevice_SetPixelShader(ps);
    set_stage(f, 0, kSelectArg2, kTexture, kCurrent, kSelectArg2, kTexture, kCurrent);   // ignored under a shader
    bind_texture(0);
    bind_texture(2);
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    CHECK(key.combiners);
    CHECK(key.combiner_textures == 0x5);   // stages 0 and 2 have textures; 1 and 3 read the backend's white texel
    CHECK(rhi::program_reads_texture(key, 2));
    CHECK_FALSE(rhi::program_reads_texture(key, 1));
    D3DDevice_SetPixelShader(0);
    D3DDevice_DeletePixelShader(ps);
    rhi::ProgramKey fixed;
    detail::pixel_key(detail::device(), fixed);
    CHECK_FALSE(fixed.combiners);
}

TEST_CASE("combiner_uniforms: the definition from the render states, constants, bump matrices and flags (spec M5-D3)") {
    D3dFixture f;
    create_jsrf_device();
    Definition def = combiner_definition(3);
    def.set(0xE0, 0x00210000);   // PSInputTexture: stage 2 reads stage 1, stage 3 reads stage 2
    DWORD ps = 0;
    REQUIRE(D3DDevice_CreatePixelShader(g_as<BYTE>(def.bytes), g(&ps)) == kS_OK);
    D3DDevice_SetPixelShader(ps);
    // Every combiner constant maps to register 0 (PSC0Mapping and PSC1Mapping are 0), so c0 of every stage turns red.
    const float red[4] = {1.0f, 0.0f, 0.0f, 1.0f};
    D3DDevice_SetPixelShaderConstant(0, g_as<float>(red), 1);
    // Stage 1's matrix in slot order: 22 BUMPENVMAT00, 23 BUMPENVMAT01, 24 BUMPENVMAT11, 25 BUMPENVMAT10 (facts §7).
    const float slots[4] = {0.5f, 0.25f, 1.0f, -0.25f};
    for (uint32_t k = 0; k < 4; ++k) {
        uint32_t bits = 0;
        std::memcpy(&bits, &slots[k], 4);
        f.set_stage_state(1, 22 + k, bits);
    }
    f.set_render_state(93, 1);   // SPECULARENABLE
    const rhi::CombinerUniforms u = detail::combiner_uniforms(detail::device());
    CHECK(u.stage_count == 3);
    CHECK(u.rgb_inputs[0] == 0xC4C80000u);
    CHECK(u.rgb_outputs[0] == 0x000000C0u);
    CHECK((u.flags & rhi::kCombinerMuxMsb) != 0);
    CHECK((u.flags & rhi::kCombinerUniqueC0) != 0);
    CHECK((u.flags & rhi::kCombinerSpecular) != 0);
    CHECK(((u.flags >> 16) & 0xFF) == 0x21u);
    for (uint32_t s = 0; s < 4; ++s) CHECK(u.texture_modes[s] == 1u);
    CHECK(u.c0[0][0] == doctest::Approx(1.0f));
    CHECK(u.c0[0][1] == doctest::Approx(0.0f));
    CHECK(u.c0[5][0] == doctest::Approx(1.0f));
    CHECK(u.c1[2][3] == doctest::Approx(1.0f));
    CHECK(u.bump[1][0] == 0.5f);     // M00
    CHECK(u.bump[1][1] == 0.25f);    // M01
    CHECK(u.bump[1][2] == -0.25f);   // M10, from slot 25
    CHECK(u.bump[1][3] == 1.0f);     // M11, from slot 24
    D3DDevice_SetPixelShader(0);
    D3DDevice_DeletePixelShader(ps);
}

TEST_CASE("CreatePixelShader warns once about a register the combiners cannot honour (spec M5 §2.2)") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    Definition good = combiner_definition(1);
    Definition reserved = combiner_definition(1);
    reserved.set(0x88, 0xC8060000);   // PSRGBInputs[0]: T0 * register 6, which is reserved
    DWORD a = 0, b = 0, c = 0;
    REQUIRE(D3DDevice_CreatePixelShader(g_as<BYTE>(good.bytes), g(&a)) == kS_OK);
    CHECK(count_log_lines_starting_with("pixel shader register") == 0);
    REQUIRE(D3DDevice_CreatePixelShader(g_as<BYTE>(reserved.bytes), g(&b)) == kS_OK);
    REQUIRE(D3DDevice_CreatePixelShader(g_as<BYTE>(reserved.bytes), g(&c)) == kS_OK);
    CHECK(count_log_lines_starting_with("pixel shader register") == 1);
    D3DDevice_DeletePixelShader(a);
    D3DDevice_DeletePixelShader(b);
    D3DDevice_DeletePixelShader(c);
}

TEST_CASE("pixel_key of the defaults with no texture is stage 0 SELECTARG1(DIFFUSE)") {
    D3dFixture f;
    create_jsrf_device();
    // Stage 0 defaults: COLOROP MODULATE(TEXTURE, CURRENT), ALPHAOP SELECTARG1(TEXTURE) (facts §5).
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    check_stage(key.stages[0], StageOp::SelectArg1, StageArg::Diffuse, StageArg::Current, StageOp::SelectArg1,
                StageArg::Diffuse, StageArg::Current);
}

TEST_CASE("pixel_uniforms: ALPHAREF / 255") {
    D3dFixture f;
    create_jsrf_device();
    f.set_render_state(kAlphaRef, 0x80);
    CHECK(detail::pixel_uniforms(detail::device()).alpha_ref == doctest::Approx(128.0f / 255.0f));
}

TEST_CASE("sampler: logo stage 0, title stage 1 and the defaults (survey §5, facts §8)") {
    D3dFixture f;
    create_jsrf_device();
    const detail::Device& d = detail::device();
    // Defaults: MAG/MIN POINT, MIP NONE, WRAP, bias 0.
    rhi::Sampler s = detail::sampler(d, 0);
    CHECK(s.mag == rhi::Filter::Point);
    CHECK(s.min == rhi::Filter::Point);
    CHECK_FALSE(s.mipmaps);
    CHECK(s.u == rhi::AddressMode::Wrap);
    CHECK(s.v == rhi::AddressMode::Wrap);
    CHECK(s.lod_bias == 0.0f);
    // Logos, stage 0: LINEAR / LINEAR / mip LINEAR, WRAP, LODBIAS -0.8 (0xBF4CCCCD).
    f.set_stage_state(0, kMagFilter, 2);
    f.set_stage_state(0, kMinFilter, 2);
    f.set_stage_state(0, kMipFilter, 2);
    f.set_stage_state(0, kLodBias, 0xBF4CCCCD);
    s = detail::sampler(d, 0);
    CHECK(s.mag == rhi::Filter::Linear);
    CHECK(s.min == rhi::Filter::Linear);
    CHECK(s.mip == rhi::Filter::Linear);
    CHECK(s.mipmaps);
    CHECK(s.lod_bias == doctest::Approx(-0.8f));
    // Title, stage 1: mip NONE (the default) and CLAMP (3).
    f.set_stage_state(1, kAddressU, 3);
    f.set_stage_state(1, kAddressV, 3);
    s = detail::sampler(d, 1);
    CHECK_FALSE(s.mipmaps);
    CHECK(s.u == rhi::AddressMode::Clamp);
    CHECK(s.v == rhi::AddressMode::Clamp);
    // MIRROR (2), and CLAMPTOEDGE (5) drawn as Clamp; mip POINT (1).
    f.set_stage_state(2, kAddressU, 2);
    f.set_stage_state(2, kAddressV, 5);
    f.set_stage_state(2, kMipFilter, 1);
    s = detail::sampler(d, 2);
    CHECK(s.u == rhi::AddressMode::Mirror);
    CHECK(s.v == rhi::AddressMode::Clamp);
    CHECK(s.mipmaps);
    CHECK(s.mip == rhi::Filter::Point);
}

TEST_CASE("viewport: D3DVIEWPORT8 shifted by the 0.53125 screen-space offset, MinZ and MaxZ as the depth range") {
    D3dFixture f;
    create_jsrf_device();
    const D3DVIEWPORT8 vp{10, 20, 300, 200, 0.25f, 0.75f};
    D3DDevice_SetViewport(g(&vp));
    const rhi::Viewport r = detail::viewport(detail::device());
    // Plan ruling R7, spec §4.3 "Viewport": the NV2A adds the screen-space offset to fixed-function positions too
    // (VIEWPORT_OFFSET; facts §2). 10 + 0.53125 and 20 + 0.53125 are exact in float.
    CHECK(r.x == 10.53125f);
    CHECK(r.y == 20.53125f);
    CHECK(r.width == 300.0f);
    CHECK(r.height == 200.0f);
    CHECK(r.min_z == 0.25f);
    CHECK(r.max_z == 0.75f);
}
