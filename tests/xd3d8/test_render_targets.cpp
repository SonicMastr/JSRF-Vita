// Off-screen render targets (spec M8-D3): a surface other than the back buffer is a pass on an rhi target texture,
// keyed by its memory, and a texture that shares that memory samples the target with texel coordinates (a linear
// texture's, scaled to 0..1). The character select renders into level 0 of a linear R5G6B5 texture this way (survey
// docs/superpowers/notes/2026-10-06-m8-survey.md §4).
#include <doctest/doctest.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "d3d_fixture.h"
#include "frame_builder.h"
#include "vertex_path.h"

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
    REQUIRE(D3DDevice_CreateVertexBuffer(sizeof kQuad64, 0, 0, 0, &vb) == kS_OK);
    BYTE* p = nullptr;
    D3DVertexBuffer_Lock(vb, 0, sizeof kQuad64, &p, 0);
    std::memcpy(p, kQuad64, sizeof kQuad64);
    D3DDevice_SetStreamSource(0, vb, sizeof(RhwVertex));
    D3DResource_Release(vb);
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
        REQUIRE(D3DDevice_CreateTexture(64, 64, 1, 0, kLinR5G6B5, 0, &texture) == kS_OK);
        REQUIRE(D3DTexture_GetSurfaceLevel(texture, 0, &level) == kS_OK);
        REQUIRE(D3DDevice_CreateImageSurface(64, 64, kLinD24S8, &depth) == kS_OK);
        D3DDevice_GetBackBuffer(0, 0, &back);
        D3DDevice_GetDepthStencilSurface(&back_depth);
    }
    ~TargetSetup() {
        D3DDevice_SetTexture(0, nullptr);
        D3DDevice_SetRenderTarget(back, back_depth);
        for (D3DResource* r : {reinterpret_cast<D3DResource*>(level), reinterpret_cast<D3DResource*>(depth),
                               reinterpret_cast<D3DResource*>(back), reinterpret_cast<D3DResource*>(back_depth),
                               reinterpret_cast<D3DResource*>(texture)})
            D3DResource_Release(r);
    }
};

}  // namespace

TEST_CASE("an off-screen target is a pass on target textures, and the back buffer's pass resumes after it") {
    D3dFixture f;
    create_jsrf_device();
    TargetSetup s;
    bind_quad();
    detail::frame();   // the frame's first pass, on the back buffer
    REQUIRE(D3DDevice_SetRenderTarget(s.level, s.depth) == kS_OK);
    D3DDevice_Clear(0, nullptr, kClearTarget | kClearZBuffer, 0xFF00FF00, 1.0f, 0);
    select_stage(f, 0);
    D3DDevice_DrawVertices(6, 0, 4);   // into the target, untextured
    REQUIRE(D3DDevice_SetRenderTarget(s.back, s.back_depth) == kS_OK);
    select_stage(f, 2);
    D3DDevice_SetTexture(0, s.texture);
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
    REQUIRE(D3DDevice_SetRenderTarget(s.level, s.depth) == kS_OK);
    const rhi::Target t = open_pass_target();
    CHECK(t.color != 0);
    const size_t passes = detail::frame().pass_count();
    REQUIRE(D3DDevice_SetRenderTarget(s.level, s.depth) == kS_OK);
    REQUIRE(D3DDevice_SetRenderTarget(nullptr, s.depth) == kS_OK);   // NULL keeps the color target
    CHECK(detail::frame().pass_count() == passes);
    // A target bound across Swap: the next frame begins on it again, with the same textures.
    REQUIRE(D3DDevice_SetRenderTarget(s.back, s.back_depth) == kS_OK);
    REQUIRE(D3DDevice_SetRenderTarget(s.level, s.depth) == kS_OK);
    D3DDevice_Swap(0);
    CHECK(detail::frame().pass_target(0) == t);
    CHECK(detail::frame().texture_creates().empty());
}

TEST_CASE("a target's textures go when its memory is freed, and new memory there gets new ones") {
    D3dFixture f;
    create_jsrf_device();
    rhi::Target first;
    {
        TargetSetup s;
        REQUIRE(D3DDevice_SetRenderTarget(s.level, s.depth) == kS_OK);
        first = open_pass_target();
        REQUIRE(first.color != 0);
    }   // back on the back buffer; every reference released: the texture and the depth surface are destroyed
    const std::vector<rhi::TextureId>& destroys = detail::frame().texture_destroys();
    CHECK(std::find(destroys.begin(), destroys.end(), first.color) != destroys.end());
    CHECK(std::find(destroys.begin(), destroys.end(), first.depth) != destroys.end());
    TargetSetup again;
    REQUIRE(D3DDevice_SetRenderTarget(again.level, again.depth) == kS_OK);
    const rhi::Target second = open_pass_target();
    CHECK(second.color != first.color);
    CHECK(second.depth != first.depth);
    D3DDevice_Swap(0);
    rhi::FrameList done;
    REQUIRE(f.frames.pop_wait(done, 0));
    CHECK(rhi::validate(done).empty());
}
