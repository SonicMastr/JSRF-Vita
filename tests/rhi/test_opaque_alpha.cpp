#include <doctest/doctest.h>
#include "opaque_alpha.h"
#include <rhi/rhi.h>
#include <xplat/xplat.h>
#include <array>
#include <cstring>
#include <limits>
#include <string>
#include "../xplat/headless.h"
#include "rhi_test_helpers.h"

namespace {
using namespace rhi;
using namespace rhi::detail;
struct Vertex { float xyz[3]; uint8_t color[4]; float uv[2][2]; };
struct Scene {
    DrawCall draw;
    std::vector<uint8_t> arena;
    Scene() {
        draw.program.vertex = VertexMode::FixedFunction;
        draw.program.alpha_test = CompareFunc::Greater;
        draw.program.tex_source[1] = TexSource::UV1;
        for (int i = 0; i < 2; ++i) {
            auto& stage = draw.program.stages[i];
            stage.color_op = stage.alpha_op = StageOp::Modulate;
            stage.color_arg1 = stage.alpha_arg1 = StageArg::Texture;
            stage.color_arg2 = stage.alpha_arg2 = i ? StageArg::Current : StageArg::Diffuse;
        }
        draw.layout = {sizeof(Vertex),4,{{AttribSlot::Position,AttribType::Float3,0},
            {AttribSlot::Diffuse,AttribType::UByte4Norm,12}, {AttribSlot::Tex0,AttribType::Float2,16},
            {AttribSlot::Tex1,AttribType::Float2,24}}};
        for (int i : {0,5,10,15}) draw.vertex_uniforms.world_view_proj[i] = 1;
        const Vertex verts[3] = {{{-1,-1,0},{20,40,60,255},{{0,0},{0,0}}},
                                {{1,-1,0},{60,40,20,255},{{1,0},{1,0}}},
                                {{0,1,0},{40,20,60,255},{{0.5f,1},{0.5f,1}}}};
        arena.resize(sizeof verts + 1);
        std::memcpy(arena.data()+1,verts,sizeof verts);
        draw.vertices={1,sizeof verts}; draw.count=3;
    }
    void set_float(size_t offset, float value) { std::memcpy(arena.data()+1+offset,&value,4); }
};
}
TEST_CASE("Opaque alpha: exact RGBA and compressed block alpha certificates") {
    std::array<uint8_t,16> data{}; data.fill(255);
    CHECK(opaque_texture_level(TextureFormat::RGBA8,2,2,data.data(),data.size()));
    data[7]=254; CHECK_FALSE(opaque_texture_level(TextureFormat::RGBA8,2,2,data.data(),data.size()));
    data.fill(255); CHECK_FALSE(opaque_texture_level(TextureFormat::RGBA8,2,2,data.data(),15));
    CHECK_FALSE(opaque_texture_level(TextureFormat::D24S8,2,2,data.data(),16));
    CHECK_FALSE(opaque_texture_level(TextureFormat::RGBA8,0,2,data.data(),16));
    CHECK_FALSE(opaque_texture_level(TextureFormat::RGBA8,0xffffffffu,0xffffffffu,data.data(),16));
    CHECK_FALSE(opaque_texture_level(TextureFormat::RGBA8,2,2,nullptr,16));
    data.fill(0); // BC1 equal endpoints: selector 3 is transparent.
    CHECK(opaque_texture_level(TextureFormat::BC1,4,4,data.data(),8));
    data[4]=3; CHECK_FALSE(opaque_texture_level(TextureFormat::BC1,4,4,data.data(),8));
    data[0]=1; CHECK(opaque_texture_level(TextureFormat::BC1,4,4,data.data(),8));
    data[0]=0; CHECK_FALSE(opaque_texture_level(TextureFormat::BC1,1,1,data.data(),8));
    data.fill(255); CHECK(opaque_texture_level(TextureFormat::BC2,4,4,data.data(),16));
    data[3]=0xef; CHECK_FALSE(opaque_texture_level(TextureFormat::BC2,4,4,data.data(),16));
}
TEST_CASE("Opaque alpha: uploads clear old certificates and targets never qualify") {
    TextureDesc desc{TextureFormat::RGBA8,2,2,2,TextureUsage::Sampled};
    std::array<uint8_t,16> bytes{}; bytes.fill(255); TextureAlphaLevels state;
    CHECK_FALSE(state.all_opaque(desc));
    state.update(desc,0,bytes.data(),16); CHECK_FALSE(state.all_opaque(desc));
    state.update(desc,1,bytes.data(),4); CHECK(state.all_opaque(desc));
    bytes[3]=0; state.update(desc,0,bytes.data(),16); CHECK_FALSE(state.all_opaque(desc));
    bytes[3]=255; state.update(desc,0,bytes.data(),16); CHECK(state.all_opaque(desc));
    state.update(desc,1,bytes.data(),3); CHECK_FALSE(state.all_opaque(desc));
    state.update(desc,1,bytes.data(),4); desc.usage=TextureUsage::ColorTarget; CHECK_FALSE(state.all_opaque(desc));
    desc.usage=TextureUsage::Sampled; desc.mip_levels=33; CHECK_FALSE(state.all_opaque(desc));
    state.update(desc,32,bytes.data(),4); desc.mip_levels=0; CHECK_FALSE(state.all_opaque(desc));
}
TEST_CASE("Opaque alpha: unaligned finite fixed material passes without changing draw state") {
    Scene scene;
    CHECK(opaque_stage_material(scene.draw)); CHECK(opaque_stage_vertices(scene.arena,scene.draw));
    CHECK(scene.draw.program.alpha_test==CompareFunc::Greater);
    scene.draw.pixel_uniforms.alpha_ref=0.5f; CHECK(opaque_stage_material(scene.draw));
    scene.draw.pixel_uniforms.alpha_ref=0.5001f; CHECK_FALSE(opaque_stage_material(scene.draw));
    scene.draw.pixel_uniforms.alpha_ref=0; scene.draw.program.lighting=true; CHECK_FALSE(opaque_stage_material(scene.draw));
    scene.draw.program.lighting=false; scene.draw.program.tex_matrix[0]=true; CHECK_FALSE(opaque_stage_material(scene.draw));
    scene.draw.program.tex_matrix[0]=false; scene.draw.program.vertex=VertexMode::PreTransformed;
    CHECK_FALSE(opaque_stage_material(scene.draw));
}
TEST_CASE("Opaque alpha: one uncertain vertex rejects the entire draw") {
    Scene scene;
    SUBCASE("translucent last vertex") { scene.arena[1+2*sizeof(Vertex)+15]=254; }
    SUBCASE("float color") { scene.draw.layout.attributes[1].type=AttribType::Float4; }
    SUBCASE("NaN UV") { scene.set_float(16,std::numeric_limits<float>::quiet_NaN()); }
    SUBCASE("infinite position") { scene.set_float(0,std::numeric_limits<float>::infinity()); }
    SUBCASE("negative w") { scene.draw.vertex_uniforms.world_view_proj[15]=-1; }
    SUBCASE("zero w") { scene.draw.vertex_uniforms.world_view_proj[15]=0; }
    SUBCASE("cancellation at w") { scene.draw.vertex_uniforms.world_view_proj[3]=1; }
    SUBCASE("NaN matrix") { scene.draw.vertex_uniforms.world_view_proj[0]=std::numeric_limits<float>::quiet_NaN(); }
    SUBCASE("invalid arena range") { scene.draw.vertices.size+=1; }
    SUBCASE("invalid attribute") { scene.draw.layout.attributes[2].offset=31; }
    SUBCASE("zero stride") { scene.draw.layout.stride=0; }
    SUBCASE("duplicate slot") { scene.draw.layout.attributes[3].slot=AttribSlot::Tex0; }
    SUBCASE("NaN LOD") { scene.draw.textures[0].sampler.lod_bias=std::numeric_limits<float>::quiet_NaN(); }
    CHECK_FALSE(opaque_stage_vertices(scene.arena,scene.draw));
}

TEST_CASE("Opaque alpha: missing color uses the fixed shader's opaque white default") {
    Scene scene;
    scene.draw.layout={28,3,{{AttribSlot::Position,AttribType::Float3,0},
        {AttribSlot::Tex0,AttribType::Float2,12},{AttribSlot::Tex1,AttribType::Float2,20}}};
    const float packed[3][7]={{-1,-1,0,0,0,0,0},{1,-1,0,1,0,1,0},{0,1,0,0.5f,1,0.5f,1}};
    scene.arena.resize(sizeof packed+1);
    std::memcpy(scene.arena.data()+1,packed,sizeof packed);
    scene.draw.vertices={1,sizeof packed};
    CHECK(opaque_stage_vertices(scene.arena,scene.draw));
    scene.set_float(2*28+24,std::numeric_limits<float>::quiet_NaN());
    CHECK_FALSE(opaque_stage_vertices(scene.arena,scene.draw));
}

TEST_CASE("Opaque alpha: packed coordinate classifications match the generic padded record") {
    Scene scene;
    auto packed = scene.draw;
    packed.layout={28,3,{{AttribSlot::Position,AttribType::Float3,0},
        {AttribSlot::Tex0,AttribType::Float2,12},{AttribSlot::Tex1,AttribType::Float2,20}}};
    auto padded=packed; padded.layout.stride=32;
    const uint32_t values[]={0,0x80000000,1,0x80000001,0x007fffff,0x00800000,0x3f800000,
        0x45800000,0x45800001,0x49742400,0x49742401,0x7f7fffff,0x7f800000,0xff800000,0x7fc12345,0x7f812345};
    const float vertex[7]={0,0,0,0,0,0,0};
    for (uint32_t alignment=0;alignment<4;++alignment) {
        packed.vertices={alignment,28}; padded.vertices={alignment,32};
        for (size_t field=0;field<7;++field) for (uint32_t bits:values) {
            std::vector<uint8_t> tight(28+alignment),wide(32+alignment);
            std::memcpy(tight.data()+alignment,vertex,28); std::memcpy(wide.data()+alignment,vertex,28);
            std::memcpy(tight.data()+alignment+field*4,&bits,4);
            std::memcpy(wide.data()+alignment+field*4,&bits,4);
            CHECK(opaque_stage_vertices(tight,packed)==opaque_stage_vertices(wide,padded));
        }
    }
}

// ---- Spec M27-D3: the region certificate. A texture with cut-outs is still opaque where a draw samples it. ----
namespace {
// An 8x8 RGBA8 level, every texel opaque but those listed (x, y), whose alpha is 0.
std::vector<uint8_t> rgba8_level(uint32_t size, std::initializer_list<std::pair<uint32_t, uint32_t>> transparent) {
    std::vector<uint8_t> bytes(size_t(size) * size * 4, 255);
    for (const auto& [x, y] : transparent) bytes[(size_t(y) * size + x) * 4 + 3] = 0;
    return bytes;
}
Sampler clamped() { Sampler s; s.u = s.v = AddressMode::Clamp; return s; }
}  // namespace

TEST_CASE("Opaque alpha (M27-D3): a region is opaque when every texel a bilinear sample there can read is") {
    // 8x8, one transparent texel at (7, 7): block (1, 1) of the 2x2 blocks of 4x4 texels.
    const TextureDesc desc{TextureFormat::RGBA8, 8, 8, 1, TextureUsage::Sampled};
    TextureAlphaBlocks blocks;
    CHECK_FALSE(blocks.region_opaque(desc, clamped(), {0, 0, 0.25f, 0.25f}));   // nothing uploaded
    const auto level = rgba8_level(8, {{7, 7}});
    blocks.update(desc, 0, level.data(), level.size());
    CHECK_FALSE(blocks.all_levels_opaque(desc));
    CHECK(blocks.region_possible(desc));
    // u, v in [0, 0.25]: texels -2..3 with the filter footprint and a texel of margin, clamped to 0..3: block 0.
    CHECK(blocks.region_opaque(desc, clamped(), {0, 0, 0.25f, 0.25f}));
    // Block (1, 0) and (0, 1) are opaque too; only a region reaching block (1, 1) fails.
    CHECK(blocks.region_opaque(desc, clamped(), {0.6f, 0, 0.7f, 0.25f}));
    CHECK(blocks.region_opaque(desc, clamped(), {0, 0.6f, 0.25f, 0.7f}));
    CHECK_FALSE(blocks.region_opaque(desc, clamped(), {0.6f, 0.6f, 0.7f, 0.7f}));
    CHECK_FALSE(blocks.region_opaque(desc, clamped(), {0, 0, 1, 1}));
    // The footprint: u, v at 0.45 reach texels 4 and 5 (0.45 * 8 - 0.5 + 1 = 4.1), the next block.
    CHECK_FALSE(blocks.region_opaque(desc, clamped(), {0.45f, 0.45f, 0.45f, 0.45f}));
    // Wrap: a region at the low edge also reads the high edge's texels, so [0, 0.25] reads block (1, 1).
    Sampler wrap;
    CHECK_FALSE(blocks.region_opaque(desc, wrap, {0, 0, 0.25f, 0.25f}));
    CHECK(blocks.region_opaque(desc, wrap, {0.2f, 0.2f, 0.25f, 0.25f}));
    // Wrap far from the origin is the same texels: u + 3.
    CHECK(blocks.region_opaque(desc, wrap, {3.2f, 0.2f, 3.25f, 0.25f}));
    // A wrapped span of a whole texture reads every texel: with v over blocks 0 and 1, block (1, 1) too.
    CHECK(blocks.region_opaque(desc, wrap, {0.2f, 0.6f, 0.25f, 0.7f}));
    CHECK_FALSE(blocks.region_opaque(desc, wrap, {0.2f, 0.6f, 1.3f, 0.7f}));
    // Mirror inside [0, 1] reads its own texels; outside, the certificate takes the whole texture.
    Sampler mirror; mirror.u = mirror.v = AddressMode::Mirror;
    CHECK(blocks.region_opaque(desc, mirror, {0.2f, 0.6f, 0.25f, 0.7f}));
    CHECK_FALSE(blocks.region_opaque(desc, mirror, {-0.25f, 0.6f, 0.25f, 0.7f}));
    // A target is never certified.
    TextureDesc target = desc; target.usage = TextureUsage::ColorTarget;
    CHECK_FALSE(blocks.region_opaque(target, clamped(), {0, 0, 0.25f, 0.25f}));
}

// A row of a 512-wide level holds 128 blocks, two 64-bit words: the region test reads them a word at a time.
TEST_CASE("Opaque alpha (M27-D3): a row's blocks are tested across the 64-block word boundary") {
    const TextureDesc desc{TextureFormat::RGBA8, 512, 4, 1, TextureUsage::Sampled};
    for (const uint32_t texel : {252u, 256u}) {   // block 63 (the first word's last bit), block 64 (the second's first)
        std::vector<uint8_t> level(size_t(512) * 4 * 4, 255);
        level[size_t(texel) * 4 + 3] = 0;
        TextureAlphaBlocks blocks;
        blocks.update(desc, 0, level.data(), level.size());
        const uint32_t block = texel / 4;
        // u over blocks [block - 3, block - 1] and [block + 1, block + 3] (texel centres 4 * b + 2, a footprint of
        // two texels with the margin) miss it; one that reaches block `block` finds it.
        const auto box = [](uint32_t first_block, uint32_t last_block) {
            return UvBox{float(first_block * 4 + 2) / 512, 0, float(last_block * 4 + 2) / 512, 1};
        };
        INFO("texel " << texel);
        CHECK(blocks.region_opaque(desc, clamped(), box(block - 3, block - 1)));
        CHECK(blocks.region_opaque(desc, clamped(), box(block + 1, block + 3)));
        CHECK_FALSE(blocks.region_opaque(desc, clamped(), box(block - 3, block)));
        CHECK_FALSE(blocks.region_opaque(desc, clamped(), box(block, block + 3)));
        CHECK_FALSE(blocks.region_opaque(desc, clamped(), box(0, 127)));
    }
}

TEST_CASE("Opaque alpha (M27-D3): every level must be opaque in the region, and an upload replaces a level's map") {
    const TextureDesc desc{TextureFormat::RGBA8, 8, 8, 2, TextureUsage::Sampled};
    TextureAlphaBlocks blocks;
    const auto level0 = rgba8_level(8, {{7, 7}});
    blocks.update(desc, 0, level0.data(), level0.size());
    CHECK_FALSE(blocks.region_possible(desc));                                  // level 1 never uploaded
    CHECK_FALSE(blocks.region_opaque(desc, clamped(), {0, 0, 0.25f, 0.25f}));
    const auto level1 = rgba8_level(4, {{3, 3}});                               // its one block holds a cut-out
    blocks.update(desc, 1, level1.data(), level1.size());
    CHECK(blocks.region_possible(desc));
    CHECK_FALSE(blocks.region_opaque(desc, clamped(), {0, 0, 0.25f, 0.25f}));
    const auto opaque1 = rgba8_level(4, {});
    blocks.update(desc, 1, opaque1.data(), opaque1.size());
    CHECK(blocks.region_opaque(desc, clamped(), {0, 0, 0.25f, 0.25f}));
    const auto opaque0 = rgba8_level(8, {});
    blocks.update(desc, 0, opaque0.data(), opaque0.size());
    CHECK(blocks.all_levels_opaque(desc));
    blocks.update(desc, 0, level0.data(), level0.size() - 1);                  // a level the map cannot read
    CHECK_FALSE(blocks.region_possible(desc));
}

TEST_CASE("Opaque alpha (M27-D3): compressed levels are mapped block by block, with the whole-level rule's tests") {
    // 8x8 BC1: four 8-byte blocks; block 3 (the bottom right) has color0 <= color1 and a selector 3: transparent.
    const TextureDesc desc{TextureFormat::BC1, 8, 8, 1, TextureUsage::Sampled};
    std::vector<uint8_t> bytes(32, 0);
    for (int b = 0; b < 3; ++b) bytes[size_t(b) * 8] = 1;   // color0 > color1: four-colour blocks, never transparent
    bytes[3 * 8 + 4] = 3;                                    // block 3, texel 0: selector 3
    TextureAlphaBlocks blocks;
    blocks.update(desc, 0, bytes.data(), bytes.size());
    CHECK(blocks.region_opaque(desc, clamped(), {0, 0, 0.25f, 0.25f}));
    CHECK_FALSE(blocks.region_opaque(desc, clamped(), {0.6f, 0.6f, 0.7f, 0.7f}));
    CHECK_FALSE(opaque_texture_level(TextureFormat::BC1, 8, 8, bytes.data(), bytes.size()));
    bytes[3 * 8] = 1;
    CHECK(opaque_texture_level(TextureFormat::BC1, 8, 8, bytes.data(), bytes.size()));
    blocks.update(desc, 0, bytes.data(), bytes.size());
    CHECK(blocks.all_levels_opaque(desc));
    // BC2: any 4-bit alpha below 15 makes its block transparent.
    const TextureDesc bc2{TextureFormat::BC2, 8, 4, 1, TextureUsage::Sampled};
    std::vector<uint8_t> explicit_alpha(32, 255);
    explicit_alpha[16 + 2] = 0xF0;                           // block 1, a texel of alpha 0
    blocks.update(bc2, 0, explicit_alpha.data(), explicit_alpha.size());
    CHECK(blocks.region_opaque(bc2, clamped(), {0, 0, 0.1f, 1}));
    CHECK_FALSE(blocks.region_opaque(bc2, clamped(), {0.9f, 0, 1, 1}));
}

TEST_CASE("Opaque alpha (M27-D3): the vertex scan gives each stage's UV box") {
    Scene scene;
    UvBox boxes[2];
    REQUIRE(opaque_stage_vertices(scene.arena, scene.draw, boxes));
    CHECK(boxes[0].u0 == 0); CHECK(boxes[0].v0 == 0); CHECK(boxes[0].u1 == 1); CHECK(boxes[0].v1 == 1);
    scene.set_float(2 * sizeof(Vertex) + 24, 0.75f);   // vertex 2's UV1.x
    REQUIRE(opaque_stage_vertices(scene.arena, scene.draw, boxes));
    CHECK(boxes[1].u1 == 1); CHECK(boxes[1].u0 == 0);
    scene.set_float(1 * sizeof(Vertex) + 24, 0.5f);    // vertex 1's UV1.x: now 0.5..0.75 but vertex 0 has 0
    REQUIRE(opaque_stage_vertices(scene.arena, scene.draw, boxes));
    CHECK(boxes[1].u0 == 0); CHECK(boxes[1].u1 == 0.75f);
    CHECK(boxes[0].u1 == 1);
    // The packed 28-byte record gives the same boxes.
    const float packed[3][7] = {{-1, -1, 0, 0.25f, 0.5f, 0.125f, 0.25f}, {1, -1, 0, 0.75f, 0.5f, 0.5f, 0.25f},
                                {0, 1, 0, 0.5f, 0.625f, 0.25f, 0.375f}};
    scene.draw.layout = {28, 3, {{AttribSlot::Position, AttribType::Float3, 0},
                                 {AttribSlot::Tex0, AttribType::Float2, 12}, {AttribSlot::Tex1, AttribType::Float2, 20}}};
    scene.arena.resize(sizeof packed + 1);
    std::memcpy(scene.arena.data() + 1, packed, sizeof packed);
    scene.draw.vertices = {1, sizeof packed};
    REQUIRE(opaque_stage_vertices(scene.arena, scene.draw, boxes));
    CHECK(boxes[0].u0 == 0.25f); CHECK(boxes[0].u1 == 0.75f); CHECK(boxes[0].v0 == 0.5f); CHECK(boxes[0].v1 == 0.625f);
    CHECK(boxes[1].u0 == 0.125f); CHECK(boxes[1].u1 == 0.5f); CHECK(boxes[1].v0 == 0.25f); CHECK(boxes[1].v1 == 0.375f);
    // A stage without a UV attribute samples the fixed program's default (0, 0).
    scene.draw.layout.count = 2;
    REQUIRE(opaque_stage_vertices(scene.arena, scene.draw, boxes));
    CHECK(boxes[1].u0 == 0); CHECK(boxes[1].u1 == 0); CHECK(boxes[1].v0 == 0); CHECK(boxes[1].v1 == 0);
}

// Spec M27-D3: the run summary, which a renderer keeps for a resident run, gives the scan's answer per draw from the
// position box's corners: w is affine in the position, so its least value over the box is at a corner, and the margin's
// magnitude term is convex, so its greatest is at one too.
TEST_CASE("Opaque alpha (M27-D3): a run summary certifies what the vertex scan certifies, from its box's corners") {
    Scene scene;
    RunSummary summary;
    REQUIRE(summarize_stage_run(scene.arena, scene.draw, summary));
    CHECK(summary.low[0] == -1); CHECK(summary.high[0] == 1); CHECK(summary.low[1] == -1); CHECK(summary.high[1] == 1);
    CHECK(summary.boxes[0].u1 == 1); CHECK(summary.boxes[0].v1 == 1);
    CHECK(summary_certifies(summary, scene.draw));
    CHECK(opaque_stage_vertices(scene.arena, scene.draw));
    // The draw's transform decides per draw: negative or cancelling w fails both.
    DrawCall flipped = scene.draw;
    flipped.vertex_uniforms.world_view_proj[15] = -1;
    CHECK_FALSE(summary_certifies(summary, flipped));
    CHECK_FALSE(opaque_stage_vertices(scene.arena, flipped));
    DrawCall cancelling = scene.draw;
    cancelling.vertex_uniforms.world_view_proj[3] = 1;   // w = x + 1: zero at x = -1
    CHECK_FALSE(summary_certifies(summary, cancelling));
    // So does a material the certificate does not cover.
    DrawCall lit = scene.draw;
    lit.program.lighting = true;
    CHECK_FALSE(summary_certifies(summary, lit));
    // A vertex the run cannot certify whatever the transform (a translucent colour, a NaN UV) fails the summary.
    Scene translucent;
    translucent.arena[1 + 2 * sizeof(Vertex) + 15] = 254;
    CHECK_FALSE(summarize_stage_run(translucent.arena, translucent.draw, summary));
    Scene nan_uv;
    nan_uv.set_float(16, std::numeric_limits<float>::quiet_NaN());
    CHECK_FALSE(summarize_stage_run(nan_uv.arena, nan_uv.draw, summary));
}

// M17-D20: both renderers count every draw for which the certificate holds, before either chooses a program, so the
// counts of two renderers over the same draws are equal whatever program each then selects.
TEST_CASE("certificate decisions are counted before program selection") {
    OpaqueCounter counter;
    CHECK(counter.certified() == 0);
    counter.note(false);
    CHECK(counter.certified() == 0);   // a draw the certificate rejects is not counted
    counter.note(true);
    counter.note(false);
    counter.note(true);
    CHECK(counter.certified() == 2);

    // The decision is the certificate's own: a material that fails it is not counted, one that passes is.
    Scene scene;
    OpaqueCounter decisions;
    decisions.note(opaque_stage_material(scene.draw) && opaque_stage_vertices(scene.arena, scene.draw));
    CHECK(decisions.certified() == 1);
    scene.set_float(16, std::numeric_limits<float>::quiet_NaN());
    decisions.note(opaque_stage_material(scene.draw) && opaque_stage_vertices(scene.arena, scene.draw));
    CHECK(decisions.certified() == 1);
}

// The GLES2 backend counts the certificate before it picks a program, and reports the count on its own line.
TEST_CASE("GLES2 reports the certificate count: certified draws only, whatever program they get") {
    uint32_t flags = XPLAT_WINDOW_HIDDEN;
#if !defined(__vita__)
    flags |= XPLAT_WINDOW_OPENGL_ES;
#endif
    xplat_window* window = xplat_window_create_ex("opaque certificate count", 64, 64, flags);
    if (skip_without_video(window)) return;
    REQUIRE_MESSAGE(window, xplat_last_error());
    std::vector<std::string> lines;
    rhi::GpuOptions options;
    options.log = [&](const std::string& line) { lines.push_back(line); };
    std::string reason;
    auto backend = rhi::create_gles2_backend(window, options, reason);
    if (!backend && rhi_test::gles2_unavailable(reason)) {
        MESSAGE(reason);
        xplat_window_destroy(window);
        return;
    }
    REQUIRE_MESSAGE(backend, reason);

    Scene scene;
    std::array<uint8_t, 16> opaque_texels; opaque_texels.fill(255);
    std::array<uint8_t, 16> clear_texels = opaque_texels; clear_texels[3] = 0;   // one transparent texel
    rhi::FrameList frame;
    frame.begin_frame(1);
    frame.create_texture(1, {TextureFormat::RGBA8, 2, 2, 1});
    frame.create_texture(2, {TextureFormat::RGBA8, 2, 2, 1});
    frame.create_texture(3, {TextureFormat::RGBA8, 2, 2, 1});
    frame.update_texture(1, 0, opaque_texels.data(), opaque_texels.size());
    frame.update_texture(2, 0, opaque_texels.data(), opaque_texels.size());
    frame.update_texture(3, 0, clear_texels.data(), clear_texels.size());
    rhi::ClearOp clear; clear.color = clear.depth = clear.stencil = true; clear.rgba[3] = 1;
    frame.begin_pass(rhi::Target::Backbuffer, clear);
    auto draw = scene.draw;
    draw.vertices = frame.append(scene.arena.data() + 1, scene.arena.size() - 1);
    draw.textures[0].texture = 1; draw.textures[1].texture = 2;
    frame.draw(draw);   // certified
    frame.draw(draw);   // certified again
    draw.textures[1].texture = 3;
    frame.draw(draw);   // a transparent texel: the certificate does not hold
    frame.end_pass(); frame.present();
    REQUIRE_MESSAGE(backend->execute(frame, reason), reason);
    backend->report_statistics();

    size_t certificate_lines = 0;
    for (const std::string& line : lines) {
        if (line.rfind("GLES2 opaque certificate:", 0) != 0) continue;
        ++certificate_lines;
        CHECK(line == "GLES2 opaque certificate: 2 draws");
    }
    CHECK(certificate_lines == 1);
    backend.reset();
    xplat_window_destroy(window);
}
