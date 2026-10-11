// Off-screen render targets (spec M8-D3): a surface other than the back buffer is a pass on an rhi target texture,
// keyed by its memory, and a texture that shares that memory samples the target with texel coordinates (a linear
// texture's, scaled to 0..1). The character select renders into level 0 of a linear R5G6B5 texture this way (survey
// docs/superpowers/notes/2026-10-06-m8-survey.md §4).
#include <doctest/doctest.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "d3d_fixture.h"
#include "draw_stats.h"
#include "frame_builder.h"
#include "render_states.h"
#include "vertex_path.h"
#include "../xshader/microcode_builder.h"
#include <rhi/native_vertices.h>
#include <xshader/xshader.h>

using namespace xd3d8;

namespace {

constexpr DWORD kLinR5G6B5 = 0x11;   // D3DFMT_LIN_R5G6B5, the character select's target
constexpr DWORD kLinD24S8 = 0x2E;    // D3DFMT_LIN_D24S8, its depth surface

// FVF 0x1C4 (XYZRHW | DIFFUSE | SPECULAR | TEX1), 32 bytes.
struct RhwVertex {
    float x, y, z, rhw;
    uint32_t diffuse, specular;
    float u, v;
};

// A 64x64 quad in pixels with texel UVs (0..64), the way a game draws from a linear texture.
const RhwVertex kQuad64[4] = {
    {0.0f, 0.0f, 0.5f, 1.0f, 0xFFFFFFFF, 0, 0.0f, 0.0f},
    {63.46875f, 0.0f, 0.5f, 1.0f, 0xFFFFFFFF, 0, 64.0f, 0.0f},
    {0.0f, 63.46875f, 0.5f, 1.0f, 0xFFFFFFFF, 0, 0.0f, 64.0f},
    {63.46875f, 63.46875f, 0.5f, 1.0f, 0xFFFFFFFF, 0, 64.0f, 64.0f},
};

void bind_quad() {
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(sizeof kQuad64, 0, 0, 0, out(vb)) == kS_OK);
    BYTE* p = nullptr;
    D3DVertexBuffer_Lock(gp(vb), 0, sizeof kQuad64, out(p), 0);
    std::memcpy(p, kQuad64, sizeof kQuad64);
    D3DDevice_SetStreamSource(0, gp(vb), sizeof(RhwVertex));
    D3DResource_Release(resource(vb));
    D3DDevice_SetVertexShader(0x1C4);
}

// Stage 0 SELECTARG1(`arg`) for colour and alpha: D3DTA_DIFFUSE 0 or D3DTA_TEXTURE 2 (D3DTOP_SELECTARG1 is 2).
void select_stage(D3dFixture& f, DWORD arg) {
    f.set_stage_state(0, 12, 2);     // COLOROP
    f.set_stage_state(0, 14, arg);   // COLORARG1
    f.set_stage_state(0, 16, 2);     // ALPHAOP
    f.set_stage_state(0, 18, arg);   // ALPHAARG1
}

detail::ClipVertex clip_vertex(const rhi::DrawCall& c, uint32_t i) {
    detail::ClipVertex v;
    std::memcpy(&v, detail::frame().arena().data() + c.vertices.offset + i * sizeof v, sizeof v);
    return v;
}

// The target of the frame's open (last) pass.
rhi::Target open_pass_target() {
    const rhi::FrameList& f = detail::frame();
    return f.pass_target(f.pass_count() - 1);
}

const rhi::TextureCreate* create_of(const rhi::FrameList& f, rhi::TextureId id) {
    for (const rhi::TextureCreate& c : f.texture_creates())
        if (c.id == id) return &c;
    return nullptr;
}

// The character select's setup: a 64x64 linear texture, its level 0 as the target, a 64x64 depth surface.
struct TargetSetup {
    D3DTexture* texture = nullptr;
    D3DSurface* level = nullptr;
    D3DSurface* depth = nullptr;
    D3DSurface* back = nullptr;
    D3DSurface* back_depth = nullptr;
    TargetSetup() {
        REQUIRE(D3DDevice_CreateTexture(64, 64, 1, 0, kLinR5G6B5, 0, out(texture)) == kS_OK);
        REQUIRE(D3DTexture_GetSurfaceLevel(gp(texture), 0, out(level)) == kS_OK);
        REQUIRE(D3DDevice_CreateImageSurface(64, 64, kLinD24S8, out(depth)) == kS_OK);
        D3DDevice_GetBackBuffer(0, 0, out(back));
        D3DDevice_GetDepthStencilSurface(out(back_depth));
    }
    ~TargetSetup() {
        D3DDevice_SetTexture(0, nullptr);
        D3DDevice_SetRenderTarget(gp(back), gp(back_depth));
        for (D3DResource* r : {reinterpret_cast<D3DResource*>(level), reinterpret_cast<D3DResource*>(depth),
                               reinterpret_cast<D3DResource*>(back), reinterpret_cast<D3DResource*>(back_depth),
                               reinterpret_cast<D3DResource*>(texture)})
            D3DResource_Release(resource(r));
    }
};

}  // namespace

TEST_CASE("an off-screen target is a pass on target textures, and the back buffer's pass resumes after it") {
    D3dFixture f;
    create_jsrf_device();
    TargetSetup s;
    bind_quad();
    detail::frame();   // the frame's first pass, on the back buffer
    REQUIRE(D3DDevice_SetRenderTarget(gp(s.level), gp(s.depth)) == kS_OK);
    D3DDevice_Clear(0, nullptr, kClearTarget | kClearZBuffer, 0xFF00FF00, 1.0f, 0);
    select_stage(f, 0);
    D3DDevice_DrawVertices(6, 0, 4);   // into the target, untextured
    REQUIRE(D3DDevice_SetRenderTarget(gp(s.back), gp(s.back_depth)) == kS_OK);
    select_stage(f, 2);
    D3DDevice_SetTexture(0, gp(s.texture));
    D3DDevice_DrawVertices(6, 0, 4);   // on screen, sampling what the target drew

    const rhi::FrameList& fr = detail::frame();
    REQUIRE(fr.pass_count() == 3);
    CHECK(fr.pass_target(0) == rhi::Target::Backbuffer);
    const rhi::Target t = fr.pass_target(1);
    CHECK(t.color != 0);
    CHECK(t.depth != 0);
    CHECK(fr.pass_target(2) == rhi::Target::Backbuffer);
    const rhi::TextureCreate* color = create_of(fr, t.color);
    const rhi::TextureCreate* depth = create_of(fr, t.depth);
    REQUIRE(color);
    REQUIRE(depth);
    CHECK(color->desc.usage == rhi::TextureUsage::ColorTarget);
    CHECK(color->desc.format == rhi::TextureFormat::RGBA8);
    CHECK(color->desc.width == 64);
    CHECK(color->desc.height == 64);
    CHECK(depth->desc.usage == rhi::TextureUsage::DepthTarget);
    CHECK(depth->desc.format == rhi::TextureFormat::D24S8);
    // The clear is the target's: recorded inside its pass.
    REQUIRE(fr.clears().size() == 1);
    CHECK(fr.clears()[0].color);
    CHECK(fr.clears()[0].rgba[1] == 1.0f);
    // The draw into the target maps its pixels onto the 64x64 target; the one on screen samples the target.
    REQUIRE(fr.draws().size() == 2);
    CHECK(fr.draws()[0].viewport.width == 64.0f);
    CHECK(fr.draws()[0].viewport.height == 64.0f);
    CHECK(clip_vertex(fr.draws()[0], 3).position[0] == doctest::Approx(1.0f));   // the far corner is the right edge
    CHECK(fr.draws()[1].viewport.width == 640.0f);
    CHECK(fr.draws()[1].textures[0].texture == t.color);
    // A linear texture is addressed in texels (0..64); the GPU samples 0..1.
    CHECK(clip_vertex(fr.draws()[1], 3).uv[0][0] == 1.0f);
    CHECK(clip_vertex(fr.draws()[1], 3).uv[0][1] == 1.0f);
    CHECK(detail::device().stats.executed == 2);
    D3DDevice_Swap(0);
    rhi::FrameList done;
    REQUIRE(f.frames.pop_wait(done, 0));
    CHECK(rhi::validate(done).empty());
}

TEST_CASE("a frame begins on the bound target, and rebinding the same target keeps the pass") {
    D3dFixture f;
    create_jsrf_device();
    TargetSetup s;   // CreateTexture records its create, so a frame is open on the back buffer
    REQUIRE(D3DDevice_SetRenderTarget(gp(s.level), gp(s.depth)) == kS_OK);
    const rhi::Target t = open_pass_target();
    CHECK(t.color != 0);
    const size_t passes = detail::frame().pass_count();
    REQUIRE(D3DDevice_SetRenderTarget(gp(s.level), gp(s.depth)) == kS_OK);
    REQUIRE(D3DDevice_SetRenderTarget(nullptr, gp(s.depth)) == kS_OK);   // NULL keeps the color target
    CHECK(detail::frame().pass_count() == passes);
    // A target bound across Swap: the next frame begins on it again, with the same textures.
    REQUIRE(D3DDevice_SetRenderTarget(gp(s.back), gp(s.back_depth)) == kS_OK);
    REQUIRE(D3DDevice_SetRenderTarget(gp(s.level), gp(s.depth)) == kS_OK);
    D3DDevice_Swap(0);
    CHECK(detail::frame().pass_target(0) == t);
    CHECK(detail::frame().texture_creates().empty());
}

TEST_CASE("GPU vertex recording keeps target texel normalization outside the copied raw inputs") {
    D3dFixture f;
    create_jsrf_device();
    TargetSetup target;
    REQUIRE(D3DDevice_SetRenderTarget(gp(target.level),gp(target.depth)) == kS_OK);
    REQUIRE(D3DDevice_SetRenderTarget(gp(target.back),gp(target.back_depth)) == kS_OK);
    const D3DVIEWPORT8 viewport{0,0,640,480,0,1};
    D3DDevice_SetViewport(g(&viewport));
    using namespace xshader_test;
    Fields position;
    position.mac = kMacMov; position.a_mux = kMuxInput;
    position.out_address = output_address(0); position.out_mask = 15;
    auto uv = position; uv.input = 1; uv.out_address = output_address(9); uv.out_mask = 12; uv.final = 1;
    const auto code = program({encode(position),encode(uv)});
    const DWORD declaration[] = {0x20000000,0x40420000,0x40220001,0xFFFFFFFF};
    DWORD handle = 0;
    set_gpu_vertex_recording(true);
    REQUIRE(D3DDevice_CreateVertexShader(g(declaration,4),g(code.data(),code.size()),g(&handle),0) == kS_OK);
    D3DDevice_SetVertexShader(handle);
    struct Raw {float position[4],texel[2];};
    const Raw vertices[] = {{{0,480,0.5f,1},{0,64}},{{0,-480,0.5f,1},{0,-64}},{{1280,480,0.5f,1},{128,64}}};
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(sizeof vertices,0,0,0,out(vb)) == kS_OK);
    BYTE* bytes = nullptr;
    D3DVertexBuffer_Lock(gp(vb),0,sizeof vertices,out(bytes),0);
    std::memcpy(bytes,vertices,sizeof vertices);
    D3DDevice_SetStreamSource(0,gp(vb),sizeof(Raw));
    D3DResource_Release(resource(vb));
    select_stage(f,2);
    D3DDevice_SetTexture(0,gp(target.texture));
    D3DDevice_DrawVertices(6,0,3);
    set_gpu_vertex_recording(false);
    const auto& frame = detail::frame();
    REQUIRE(frame.draws().size() == 1);
    const auto& draw = frame.draws()[0];
    REQUIRE(draw.program.vertex == rhi::VertexMode::Nv2a);
    CHECK(draw.vertex_texture_scale[0][0] == 1.0f/64);
    CHECK(draw.vertex_texture_scale[0][1] == 1.0f/64);
    CHECK(std::memcmp(frame.arena().data()+draw.vertices.offset,vertices,sizeof vertices) == 0);
    rhi::NativeVertexFallback fallback;
    std::string reason;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(frame,draw,fallback,reason),reason);
    xshader::VertexOut last;
    std::memcpy(&last,fallback.storage.arena().data()+fallback.draw.vertices.offset+2*sizeof last,sizeof last);
    CHECK(last.t[0][0] == 2); CHECK(last.t[0][1] == 1);
    D3DDevice_SetVertexShader(0);
    D3DDevice_DeleteVertexShader(handle);
}

TEST_CASE("a target's textures go when its memory is freed, and new memory there gets new ones") {
    D3dFixture f;
    create_jsrf_device();
    rhi::Target first;
    {
        TargetSetup s;
        REQUIRE(D3DDevice_SetRenderTarget(gp(s.level), gp(s.depth)) == kS_OK);
        first = open_pass_target();
        REQUIRE(first.color != 0);
    }   // back on the back buffer; every reference released: the texture and the depth surface are destroyed
    const std::vector<rhi::TextureId>& destroys = detail::frame().texture_destroys();
    CHECK(std::find(destroys.begin(), destroys.end(), first.color) != destroys.end());
    CHECK(std::find(destroys.begin(), destroys.end(), first.depth) != destroys.end());
    TargetSetup again;
    REQUIRE(D3DDevice_SetRenderTarget(gp(again.level), gp(again.depth)) == kS_OK);
    const rhi::Target second = open_pass_target();
    CHECK(second.color != first.color);
    CHECK(second.depth != first.depth);
    D3DDevice_Swap(0);
    rhi::FrameList done;
    REQUIRE(f.frames.pop_wait(done, 0));
    CHECK(rhi::validate(done).empty());
}

TEST_CASE("a draw that samples the target it draws to is skipped with reason feedback, not sent to the GPU") {
    D3dFixture f;
    create_jsrf_device();
    TargetSetup s;
    bind_quad();
    REQUIRE(D3DDevice_SetRenderTarget(gp(s.level), gp(s.depth)) == kS_OK);
    select_stage(f, 2);
    D3DDevice_SetTexture(0, gp(s.texture));   // the texture whose level 0 is the target
    const size_t draws = detail::frame().draws().size();
    D3DDevice_DrawVertices(6, 0, 4);
    CHECK(detail::frame().draws().size() == draws);
    CHECK(detail::device().stats.skipped[size_t(detail::SkipReason::Feedback)] == 1);
    CHECK(std::string(detail::skip_reason_name(detail::SkipReason::Feedback)) == "feedback");
}

TEST_CASE("a target without a depth surface draws with no depth or stencil test") {
    D3dFixture f;
    create_jsrf_device();
    TargetSetup s;
    bind_quad();
    f.set_render_state(detail::kRsZEnable, 1);
    REQUIRE(D3DDevice_SetRenderTarget(gp(s.level), nullptr) == kS_OK);
    CHECK(open_pass_target().depth == 0);
    select_stage(f, 0);
    D3DDevice_DrawVertices(6, 0, 4);
    const rhi::DrawCall& d = detail::frame().draws().back();
    CHECK_FALSE(d.pipeline.depth_enable);
    CHECK_FALSE(d.pipeline.depth_write);
    CHECK_FALSE(d.pipeline.stencil.enable);
}

TEST_CASE("a fixed-function stage that samples a target is scaled through its texture matrix") {
    D3dFixture f;
    create_jsrf_device();
    TargetSetup s;
    REQUIRE(D3DDevice_SetRenderTarget(gp(s.level), gp(s.depth)) == kS_OK);   // the target exists once it is drawn to
    const rhi::Target t = open_pass_target();
    REQUIRE(D3DDevice_SetRenderTarget(gp(s.back), gp(s.back_depth)) == kS_OK);
    // FVF 0x102 (XYZ | TEX1): a fixed-function draw, its UVs read by the GPU from the game's vertices.
    struct UvVertex {
        float x, y, z, u, v;
    };
    const UvVertex triangle[3] = {{0, 0, 0, 0, 0}, {1, 0, 0, 64, 0}, {0, 1, 0, 0, 64}};
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(sizeof triangle, 0, 0, 0, out(vb)) == kS_OK);
    BYTE* p = nullptr;
    D3DVertexBuffer_Lock(gp(vb), 0, sizeof triangle, out(p), 0);
    std::memcpy(p, triangle, sizeof triangle);
    D3DDevice_SetStreamSource(0, gp(vb), sizeof(UvVertex));
    D3DResource_Release(resource(vb));
    D3DDevice_SetVertexShader(0x102);
    select_stage(f, 2);
    D3DDevice_SetTexture(0, gp(s.texture));
    D3DDevice_DrawVertices(5, 0, 3);
    const rhi::DrawCall& d = detail::frame().draws().back();
    REQUIRE(d.program.vertex == rhi::VertexMode::FixedFunction);
    CHECK(d.program.tex_matrix[0]);
    // (u, v, 1, 0) x M = (u / 64, v / 64, 0, 1), what the program reads without a matrix, scaled.
    const float expected[16] = {1.0f / 64, 0, 0, 0, 0, 1.0f / 64, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0};
    for (int i = 0; i < 16; ++i) CHECK(d.vertex_uniforms.tex_matrix[0][i] == expected[i]);
    CHECK(d.textures[0].texture == t.color);
}

TEST_CASE("memory that now holds a surface of another size gets new target textures, logged as created") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    TargetSetup s;
    REQUIRE(D3DDevice_SetRenderTarget(gp(s.level), nullptr) == kS_OK);
    const rhi::Target first = open_pass_target();
    CHECK(count_log_lines_starting_with("d3d: color target 64x64 format 0x11 at ") == 1);
    // The game rebuilds the header in place for a 32x32 surface on the same memory (pitch 64 bytes).
    D3DDevice_SetRenderTarget(gp(s.back), gp(s.back_depth));
    s.level->Size = (31u << 12) | 31u | (0u << 24);
    REQUIRE(D3DDevice_SetRenderTarget(gp(s.level), nullptr) == kS_OK);
    const rhi::Target second = open_pass_target();
    CHECK(second.color != first.color);
    const std::vector<rhi::TextureId>& destroys = detail::frame().texture_destroys();
    CHECK(std::find(destroys.begin(), destroys.end(), first.color) != destroys.end());
    const rhi::TextureCreate* created = create_of(detail::frame(), second.color);
    REQUIRE(created);
    CHECK(created->desc.width == 32);
    CHECK(created->desc.height == 32);
    s.level->Size = (63u << 12) | 63u | (1u << 24);   // back to 64x64 for the fixture's teardown
}
