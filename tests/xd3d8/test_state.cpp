// State setters write the XDK's shadow slots and dirty bits (spec M3a-D5, notes §2.2), because the game reads them
// back (GetRenderState at 0x001507C0 reads [State*4 + 0x19E0E0]).
#include <doctest/doctest.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "d3d_fixture.h"
#include "guest_ptr.h"
#include "shadows.h"
#include "state.h"

using namespace xd3d8;

namespace {

constexpr uint32_t kDirty = 0x0019DED8;

uint32_t float_bits(float f) {
    uint32_t v;
    std::memcpy(&v, &f, 4);
    return v;
}

}  // namespace

TEST_CASE("complex render-state setters write their D3D_g_ComplexRenderState slot and dirty bits") {
    D3dFixture f;
    create_jsrf_device();
    struct Row {
        void(XBOXAPI* setter)(DWORD);
        uint32_t slot;
        uint32_t dirty;
    };
    // notes §2.2, one row per setter; re-checked against the disassembly of each function that ORs 0x0019DED8.
    // MultiSampleMode re-runs SetRenderTarget when the target is the back buffer (0x0018E8A0), whose tail calls
    // SetViewport and so ORs 0x100; MultiSampleRenderTargetMode does the opposite test (0x0018E8D0), so with the back
    // buffer bound it only writes its slot (the offscreen case is its own test below).
    const Row rows[] = {
        {&D3DDevice_SetRenderState_PSTextureModes, 0x0019E2B4, 0x4000},
        {&D3DDevice_SetRenderState_VertexBlend, 0x0019E2B8, 0x200},
        {&D3DDevice_SetRenderState_FogColor, 0x0019E2BC, 0},
        {&D3DDevice_SetRenderState_FillMode, 0x0019E2C0, 0},
        {&D3DDevice_SetRenderState_BackFillMode, 0x0019E2C4, 0},
        {&D3DDevice_SetRenderState_TwoSidedLighting, 0x0019E2C8, 0x1000},
        {&D3DDevice_SetRenderState_NormalizeNormals, 0x0019E2CC, 0x200},
        {&D3DDevice_SetRenderState_ZEnable, 0x0019E2D0, 0},
        {&D3DDevice_SetRenderState_StencilEnable, 0x0019E2D4, 0},
        {&D3DDevice_SetRenderState_StencilFail, 0x0019E2D8, 0},
        {&D3DDevice_SetRenderState_FrontFace, 0x0019E2DC, 0},
        {&D3DDevice_SetRenderState_CullMode, 0x0019E2E0, 0},
        {&D3DDevice_SetRenderState_TextureFactor, 0x0019E2E4, 0},
        {&D3DDevice_SetRenderState_ZBias, 0x0019E2E8, 0},
        {&D3DDevice_SetRenderState_LogicOp, 0x0019E2EC, 0},
        {&D3DDevice_SetRenderState_EdgeAntiAlias, 0x0019E2F0, 0},
        {&D3DDevice_SetRenderState_MultiSampleAntiAlias, 0x0019E2F4, 0},
        {&D3DDevice_SetRenderState_MultiSampleMask, 0x0019E2F8, 0},
        {&D3DDevice_SetRenderState_MultiSampleMode, 0x0019E2FC, 0x100},
        {&D3DDevice_SetRenderState_MultiSampleRenderTargetMode, 0x0019E300, 0},
        {&D3DDevice_SetRenderState_ShadowFunc, 0x0019E304, 0},
        {&D3DDevice_SetRenderState_LineWidth, 0x0019E308, 0},
        {&D3DDevice_SetRenderState_Dxt1NoiseEnable, 0x0019E30C, 0},
        {&D3DDevice_SetRenderState_YuvEnable, 0x0019E310, 0},
        {&D3DDevice_SetRenderState_OcclusionCullEnable, 0x0019E314, 0},
        {&D3DDevice_SetRenderState_StencilCullEnable, 0x0019E318, 0},
        {&D3DDevice_SetRenderState_RopZCmpAlwaysRead, 0x0019E31C, 0},
        {&D3DDevice_SetRenderState_RopZRead, 0x0019E320, 0},
        {&D3DDevice_SetRenderState_DoNotCullUncompressed, 0x0019E324, 0},
    };
    uint32_t value = 0x100;
    for (const Row& r : rows) {
        INFO("slot 0x" << std::hex << r.slot);
        std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0));
        r.setter(++value);
        CHECK(f.shadow(r.slot) == value);
        CHECK(f.shadow(kDirty) == r.dirty);
    }
}

TEST_CASE("ZBias also writes the five D3D_g_RenderState slots the original derives from it (0x0018EE10)") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_SetRenderState_ZBias(4);
    CHECK(f.shadow(0x0019E2E8) == 4);
    CHECK(f.shadow(0x0019E214) == float_bits(-1.0f));   // state 0x4D: -(float)Value * 0.25
    CHECK(f.shadow(0x0019E218) == float_bits(-4.0f));   // state 0x4E: -(float)Value
    CHECK(f.shadow(0x0019E21C) == 1);                   // states 0x4F-0x51: Value != 0
    CHECK(f.shadow(0x0019E220) == 1);
    CHECK(f.shadow(0x0019E224) == 1);
    D3DDevice_SetRenderState_ZBias(0);
    CHECK(f.shadow(0x0019E21C) == 0);
    CHECK(f.shadow(0x0019E224) == 0);
    D3DDevice_SetRenderState_ZBias(0xFFFFFFFE);   // unsigned: the original adds 2^32 to a negative int
    CHECK(f.shadow(0x0019E218) == float_bits(-4294967296.0f));
    CHECK(f.shadow(0x0019E214) == float_bits(-1073741824.0f));
    CHECK(f.shadow(0x0019E21C) == 1);
}

TEST_CASE("MultiSampleMode and RenderTargetMode re-run SetRenderTarget only for their own kind of target") {
    D3dFixture f;
    create_jsrf_device();
    D3DSurface* image = nullptr;
    D3DDevice_CreateImageSurface(64, 64, 0x12, out(image));
    REQUIRE(D3DDevice_SetRenderTarget(gp(image), nullptr) == kS_OK);
    std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0));
    D3DDevice_SetRenderState_MultiSampleMode(1);   // an offscreen target is bound: nothing re-runs
    CHECK(f.shadow(kDirty) == 0);
    D3DDevice_SetRenderState_MultiSampleRenderTargetMode(1);
    CHECK(f.shadow(kDirty) == 0x100);
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, out(back));
    D3DDevice_SetRenderTarget(gp(back), nullptr);
    D3DResource_Release(resource(back));
    D3DResource_Release(resource(image));
}

TEST_CASE("SetRenderState_Simple writes no shadow slot; the game mirrors those 17 states itself") {
    D3dFixture f;
    create_jsrf_device();
    const std::vector<uint8_t> before = f.d3d_globals;
    // 0x001507EC-0x001507FA: MOV ECX,0x4037C (shade mode); MOV EDX,ESI; CALL 0x0018E930. notes §2.1.
    D3DDevice_SetRenderState_Simple(0x4037C, 0x1D01);
    CHECK(f.d3d_globals == before);
    CHECK(detail::device().state.simple.at(0x4037C) == 0x1D01);   // recorded for M3b
}

TEST_CASE("texture-stage setters write D3D_g_DeferredTextureState at 0x19DEE0 + Stage*0x80 + Type*4") {
    D3dFixture f;
    create_jsrf_device();
    f.clear_dirty();   // the default state's setters OR their own bits at CreateDevice
    D3DDevice_SetTextureState_TexCoordIndex(2, 0x00010001);
    CHECK(f.shadow(0x0019DF50 + 2 * 0x80) == 0x00010001);
    CHECK(f.shadow(kDirty) == 0x47F);
    D3DDevice_SetTextureState_BumpEnv(1, 0x16, 0x3F800000);
    CHECK(f.shadow(0x0019DEE0 + (1 * 32 + 0x16) * 4) == 0x3F800000);
    D3DDevice_SetTextureState_BorderColor(3, 0xFF00FF00);
    CHECK(f.shadow(0x0019DF54 + 3 * 0x80) == 0xFF00FF00);
    D3DDevice_SetTextureState_ColorKeyColor(0, 0x12345678);
    CHECK(f.shadow(0x0019DF58) == 0x12345678);
}

TEST_CASE("SetTransform/GetTransform round-trip, with the dirty bits of 0x0019A108") {
    D3dFixture f;
    create_jsrf_device();
    f.clear_dirty();   // the default state's setters OR their own bits at CreateDevice
    D3DMATRIX m{};
    for (int i = 0; i < 16; ++i) m.m[i / 4][i % 4] = float(i);
    D3DDevice_SetTransform(0 /*VIEW*/, g(&m));
    CHECK(f.shadow(kDirty) == 0x1200);
    D3DMATRIX back{};
    D3DDevice_GetTransform(0, g(&back));
    CHECK(back.m[3][2] == 14.0f);
    std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0));
    D3DDevice_SetTransform(1 /*PROJECTION*/, g(&m));
    CHECK(f.shadow(kDirty) == 0x200);
    std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0));
    D3DDevice_SetTransform(3 /*TEXTURE1*/, g(&m));
    CHECK(f.shadow(kDirty) == 0x400);
}

TEST_CASE("material, lights, viewport and gamma are stored and read back") {
    D3dFixture f;
    create_jsrf_device();
    f.clear_dirty();   // the default state's setters OR their own bits at CreateDevice
    D3DMATERIAL8 mat{};
    mat.Power = 8.0f;
    D3DDevice_SetMaterial(g(&mat));
    CHECK(f.shadow(kDirty) == 0x1000);
    CHECK(detail::device().state.material.Power == 8.0f);
    D3DLIGHT8 light{};
    light.Type = 3;
    D3DDevice_SetLight(5, g(&light));
    D3DDevice_LightEnable(5, 1);
    CHECK(detail::device().state.lights.at(5).light.Type == 3);
    CHECK(detail::device().state.lights.at(5).enabled);
    std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0));
    D3DVIEWPORT8 vp{0, 0, 640, 480, 0.0f, 1.0f};
    D3DDevice_SetViewport(g(&vp));
    CHECK(detail::device().state.viewport.Width == 640);
    CHECK(f.shadow(kDirty) == 0x100);
    D3DGAMMARAMP ramp{};
    ramp.green[10] = 77;
    CHECK(D3DDevice_SetGammaRamp(0, g(&ramp)) == kS_OK);
    D3DGAMMARAMP back{};
    D3DDevice_GetGammaRamp(g(&back));
    CHECK(back.green[10] == 77);
}

TEST_CASE("SetViewport clips to the render target like the original (0x0018DAA0)") {
    D3dFixture f;
    create_jsrf_device();
    D3DVIEWPORT8 vp{100, 50, 0x7FFFFFFF, 0x7FFFFFFF, 0.25f, 0.75f};
    D3DDevice_SetViewport(g(&vp));
    const D3DVIEWPORT8& stored = detail::device().state.viewport;
    CHECK(stored.X == 100);
    CHECK(stored.Y == 50);
    CHECK(stored.Width == 540);    // 640 - X
    CHECK(stored.Height == 430);   // 480 - Y
    CHECK(stored.MinZ == 0.25f);
    CHECK(stored.MaxZ == 0.75f);
}

TEST_CASE("SetRenderTarget resets the viewport to the whole new target (0x0018D0F0 ends in SetViewport)") {
    D3dFixture f;
    create_jsrf_device();
    D3DVIEWPORT8 vp{10, 10, 100, 100, 0.0f, 1.0f};
    D3DDevice_SetViewport(g(&vp));
    D3DSurface* image = nullptr;
    D3DDevice_CreateImageSurface(64, 32, 0x12, out(image));
    std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0));
    REQUIRE(D3DDevice_SetRenderTarget(gp(image), nullptr) == kS_OK);
    const D3DVIEWPORT8& stored = detail::device().state.viewport;
    CHECK(stored.X == 0);
    CHECK(stored.Y == 0);
    CHECK(stored.Width == 64);
    CHECK(stored.Height == 32);
    CHECK(stored.MinZ == 0.0f);
    CHECK(stored.MaxZ == 1.0f);
    CHECK(f.shadow(kDirty) == 0x100);
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, out(back));
    D3DDevice_SetRenderTarget(gp(back), nullptr);
    CHECK(detail::device().state.viewport.Width == 640);
    D3DResource_Release(resource(back));
    D3DResource_Release(resource(image));
}

TEST_CASE("SetTexture holds internal references and GetTexture2 hands one out") {
    D3dFixture f;
    create_jsrf_device();
    f.clear_dirty();   // the default state's setters OR their own bits at CreateDevice
    D3DTexture* tex = nullptr;
    D3DDevice_CreateTexture(16, 16, 1, 0, 0x06, 0, out(tex));
    D3DDevice_SetTexture(1, gp(tex));
    CHECK(common_internal_refs(tex->Common) == 1);
    CHECK(f.shadow(kDirty) == 0x4800);   // NULL -> texture: the format bits change and the old texture was NULL
    std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0));
    D3DDevice_SetTexture(1, gp(tex));   // the same texture again: nothing changes
    CHECK(common_internal_refs(tex->Common) == 1);
    CHECK(f.shadow(kDirty) == 0);
    D3DBaseTexture* got = nullptr;
    REQUIRE(D3DDevice_GetTexture2(1, out(got)) == kS_OK);
    CHECK(got == tex);
    CHECK(common_refcount(tex->Common) == 2);
    D3DResource_Release(resource(got));
    D3DResource_Release(resource(tex));   // the game's references are gone; the bound texture stays alive
    CHECK(tex->Data != 0);
    std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0));
    D3DDevice_SetTexture(1, nullptr);   // drops the last reference: destroyed
    CHECK(f.shadow(kDirty) == 0x4800);
}

TEST_CASE("SetTexture's dirty bits follow 0x0018DF10: 0x4800 for NULL, 0x4000 on a format change, +0x800 from NULL") {
    D3dFixture f;
    create_jsrf_device();
    auto clear_dirty = [&] { std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0)); };
    clear_dirty();   // the default state's setters OR their own bits at CreateDevice
    D3DTexture* a = nullptr;
    D3DTexture* b = nullptr;
    D3DVolumeTexture* volume = nullptr;
    D3DDevice_CreateTexture(16, 16, 1, 0, 0x06, 0, out(a));
    D3DDevice_CreateTexture(32, 32, 1, 0, 0x0B, 0, out(b));   // another format code, same Format & 0xF4 (2D, not a cube)
    D3DDevice_CreateVolumeTexture(8, 8, 4, 1, 0, 0x06, 0, out(volume));   // dimension 3: different Format & 0xF4

    // 0x0018DF53-0x0018DF9B: a NULL texture always sets the format bits to -1 and ORs 0x4800, even on a stage that is
    // already NULL (the original has no early-out).
    D3DDevice_SetTexture(0, nullptr);
    CHECK(f.shadow(kDirty) == 0x4800);
    clear_dirty();
    D3DDevice_SetTexture(0, nullptr);
    CHECK(f.shadow(kDirty) == 0x4800);

    // 0x0018E03A-0x0018E06D: the 0x800 comes from the stage's OLD texture being NULL, not from device+0x370.
    clear_dirty();
    D3DDevice_SetTexture(0, gp(a));   // NULL -> a
    CHECK(f.shadow(kDirty) == 0x4800);
    clear_dirty();
    D3DDevice_SetTexture(0, gp(b));   // a -> b, same Format & 0xF4
    CHECK(f.shadow(kDirty) == 0);
    clear_dirty();
    D3DDevice_SetTexture(0, gp(volume));   // b -> volume, different Format & 0xF4, old texture not NULL
    CHECK(f.shadow(kDirty) == 0x4000);
    clear_dirty();
    D3DDevice_SetTexture(0, nullptr);
    CHECK(f.shadow(kDirty) == 0x4800);
    D3DResource_Release(resource(a));
    D3DResource_Release(resource(b));
    D3DResource_Release(resource(volume));
}

TEST_CASE("SetStreamSource writes D3D_g_Stream and SetIndices writes the index pointer the game reads") {
    D3dFixture f;
    create_jsrf_device();
    f.clear_dirty();   // the default state's setters OR their own bits at CreateDevice
    D3DVertexBuffer* vb = nullptr;
    D3DDevice_CreateVertexBuffer(64, 0, 0, 0, out(vb));
    D3DDevice_SetStreamSource(0, gp(vb), 24);
    CHECK(f.shadow(0x0019DCE8) == 24);                                // Stride
    CHECK(f.shadow(0x0019DCF0) == detail::guest_address(vb));         // the vertex buffer
    CHECK(f.shadow(kDirty) == 0x70);
    std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0));
    D3DDevice_SetStreamSource(0, gp(vb), 24);   // same stride: 0x40
    CHECK(f.shadow(kDirty) == 0x40);
    D3DIndexBuffer* ib = nullptr;
    D3DDevice_CreateIndexBuffer(64, 0, 0x65, 0, out(ib));
    D3DDevice_SetIndices(gp(ib), 0);
    CHECK(f.shadow(0x0019DED4) == ib->Data);   // 0x00155F1A reads it and adds start*2 (notes §A)
    D3DDevice_SetIndices(nullptr, 0);
    CHECK(f.shadow(0x0019DED4) == 0);
    D3DDevice_SetStreamSource(0, nullptr, 0);
    D3DResource_Release(resource(vb));
    D3DResource_Release(resource(ib));
}

TEST_CASE("SetShaderConstantMode records the mode and ORs 0x1600") {
    D3dFixture f;
    create_jsrf_device();
    f.clear_dirty();   // the default state's setters OR their own bits at CreateDevice
    D3DDevice_SetShaderConstantMode(0x10);
    CHECK(detail::device().state.shader_constant_mode == 0x10);
    CHECK(f.shadow(kDirty) == 0x1600);
}

TEST_CASE("destroying the device releases what is still bound") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    D3DDevice_CreateTexture(16, 16, 1, 0, 0x06, 0, out(tex));
    D3DDevice_SetTexture(0, gp(tex));
    D3DResource_Release(resource(tex));   // only the device holds it now
    detail::destroy_device();   // must free the texture without crashing
    CHECK(detail::current_device() == nullptr);
}

TEST_CASE("a shadow write outside 0x19DCE0-0x19E340 is refused (Shadows guards the region)") {
    detail::Shadows s;
    std::vector<uint8_t> region(kD3DGlobalsEnd - kD3DGlobalsBase, 0);
    s.attach(region.data());
    s.write(0x0019E2B4, 7);
    CHECK(s.read(0x0019E2B4) == 7);
    CHECK(detail::Shadows::in_region(0x0019DCE0));
    CHECK_FALSE(detail::Shadows::in_region(0x0019E340));
    CHECK_FALSE(detail::Shadows::in_region(0x0019DCDC));
    CHECK(detail::Shadows::in_region(0x0019E33C));                 // the last dword
    CHECK_FALSE(detail::Shadows::in_region(0x0019E33D));           // straddles the end
    CHECK_FALSE(detail::Shadows::in_region(0xFFFFFFFE));           // address + 4 wraps past 2^32 to 2
    CHECK(detail::Shadows::in_region(0x0019DEE0, 0x448));          // the draw-state cache's bytes
    CHECK_FALSE(detail::Shadows::in_region(0x0019DCE0, 0x661));    // one byte more than the region
    CHECK_FALSE(detail::Shadows::in_region(0x0019E33C, 0xFFFFFFF0)); // a size that wraps the sum
    CHECK(s.bytes(0x0019E2B4, 4) == region.data() + (0x0019E2B4 - kD3DGlobalsBase));
}
