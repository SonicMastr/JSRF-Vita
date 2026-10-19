// Spec M18-D4.1: every xd3d8 row is classed as front only (it never sends the back a packet), front plus packet (it
// may), or exempt from the entry check. The classes are checked by what the rows do, not restated:
//   - each front-only row is called in a world where a packet would be one step away: a frame open, a texture the game
//     released still bound at stage 0, a vertex buffer and an index buffer bound and released, so that dropping D3D's
//     reference would destroy them; it must send no packet;
//   - each front-and-packet row is driven through a path that sends one.
// Every row of replacements() must have its driver here, so a new row cannot get a class nothing checks.
#include <doctest/doctest.h>

#include <xd3d8/xd3d8.h>

#include <cstring>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "../xshader/microcode_builder.h"
#include "d3d_fixture.h"
#include "recorder.h"

using namespace xd3d8;

namespace {

// Packets the front has sent the back so far.
uint64_t packets() {
    return detail::device().recorder.packets_sent();
}

// One row's driver: what it needs first (not measured; may send packets) and the call that is measured.
struct Driver {
    const char* name;
    std::function<void()> setup;
    std::function<void()> call;
};

struct ColorVertex {
    float x, y, z;
    uint32_t diffuse;
};
const ColorVertex kQuad[4] = {{0, 0, 0.5f, 0xFFFFFFFF}, {1, 0, 0.5f, 0xFFFF0000}, {0, 1, 0.5f, 0xFF00FF00},
                              {1, 1, 0.5f, 0xFF0000FF}};
const uint16_t kQuadIndices[6] = {0, 1, 2, 2, 1, 3};
const DWORD kVs144Declaration[] = {0x20000000, 0x40320000, 0x40320001, 0x40220002, 0xFFFFFFFF};

DWORD create_vertex_shader() {
    const std::vector<uint32_t> program = xshader_test::vs144_like_program();
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreateVertexShader(g(kVs144Declaration, 5), g(program.data(), program.size()), g(&handle), 0) ==
            kS_OK);
    return handle;
}

DWORD create_pixel_shader() {
    const uint8_t definition[0xF0] = {};   // D3DPIXELSHADERDEF: no combiner stage
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreatePixelShader(g_as<BYTE>(definition), g(&handle)) == kS_OK);
    return handle;
}

D3DVertexBuffer* vertex_buffer_with_quad() {
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(sizeof kQuad, 0, 0, 0, out(vb)) == kS_OK);
    BYTE* p = nullptr;
    D3DVertexBuffer_Lock(gp(vb), 0, sizeof kQuad, out(p), 0);
    std::memcpy(p, kQuad, sizeof kQuad);
    return vb;
}

// A render target on the memory of `buffer` (a vertex or index buffer): a surface header the game built itself (not
// D3D-created, so nothing frees it), over that memory, bound and drawn to once, then the back buffer again. Freeing the
// buffer then destroys the target's textures (spec M8-D3), which is the packet a buffer's last release can send.
void render_target_on(DWORD data) {
    D3DSurface* image = nullptr;
    REQUIRE(D3DDevice_CreateImageSurface(16, 16, 0x12, out(image)) == kS_OK);   // LIN_A8R8G8B8: its Format and Size
    D3DSurface& header = test_support::GuestBlock::current()->object<D3DSurface>();
    header = *image;
    header.Common = kCommonTypeSurface | 1;   // the game's own header: one game reference, not D3D-created
    header.Data = data;
    header.Parent = 0;
    D3DSurface* back = nullptr;
    D3DSurface* depth = nullptr;
    D3DDevice_GetBackBuffer(0, 0, out(back));
    D3DDevice_GetDepthStencilSurface(out(depth));
    REQUIRE(D3DDevice_SetRenderTarget(gp(&header), nullptr) == kS_OK);
    D3DDevice_Clear(0, nullptr, 0x1, 0, 1.0f, 0);   // the target's texture is made with the frame's pass on it
    REQUIRE(D3DDevice_SetRenderTarget(gp(back), gp(depth)) == kS_OK);
}

// ---- Front-only rows ----

// The world the front-only rows run in (the comment at the top).
struct FrontOnlyWorld {
    D3DTexture* texture = nullptr;        // a live texture at stage 1
    D3DSurface* level = nullptr;          // its level 0
    D3DVolumeTexture* volume = nullptr;
    D3DVertexBuffer* free_vb = nullptr;   // a live vertex buffer bound nowhere
    D3DSurface* image_a = nullptr;        // two linear surfaces of one format, for CopyRects
    D3DSurface* image_b = nullptr;
    DWORD vertex_shader = 0;
    DWORD pixel_shader = 0;
};

FrontOnlyWorld make_front_only_world() {
    FrontOnlyWorld w;
    D3DDevice_Clear(0, nullptr, 0x1, 0, 1.0f, 0);   // a frame is open
    D3DTexture* released = nullptr;
    REQUIRE(D3DDevice_CreateTexture(8, 8, 1, 0, 0x06, 0, out(released)) == kS_OK);
    D3DDevice_SetTexture(0, gp(released));
    D3DResource_Release(resource(released));        // D3D's reference is the last: dropping it destroys the texture
    REQUIRE(D3DDevice_CreateTexture(8, 8, 1, 0, 0x06, 0, out(w.texture)) == kS_OK);
    D3DDevice_SetTexture(1, gp(w.texture));
    REQUIRE(D3DTexture_GetSurfaceLevel(gp(w.texture), 0, out(w.level)) == kS_OK);
    REQUIRE(D3DDevice_CreateVolumeTexture(8, 8, 8, 1, 0, 0x06, 0, out(w.volume)) == kS_OK);
    D3DVertexBuffer* vb = vertex_buffer_with_quad();
    D3DDevice_SetStreamSource(0, gp(vb), sizeof(ColorVertex));
    D3DResource_Release(resource(vb));
    D3DIndexBuffer* ib = nullptr;
    REQUIRE(D3DDevice_CreateIndexBuffer(12, 0, 0, 0, out(ib)) == kS_OK);
    D3DDevice_SetIndices(gp(ib), 0);
    D3DResource_Release(resource(ib));
    w.free_vb = vertex_buffer_with_quad();
    REQUIRE(D3DDevice_CreateImageSurface(16, 16, 0x12, out(w.image_a)) == kS_OK);
    REQUIRE(D3DDevice_CreateImageSurface(16, 16, 0x12, out(w.image_b)) == kS_OK);
    w.vertex_shader = create_vertex_shader();
    w.pixel_shader = create_pixel_shader();
    return w;
}

// A complex render-state setter called with 0: each only stores its slot and ORs dirty bits.
#define JSRF_STATE_ROW(fn) Driver{#fn, nullptr, [] { fn(0); }}

std::vector<Driver> front_only_drivers(FrontOnlyWorld& w) {
    return {
        {"D3DDevice_AddRef", nullptr, [] { D3DDevice_AddRef(); }},
        {"D3DDevice_Release", [] { D3DDevice_AddRef(); }, [] { D3DDevice_Release(); }},
        {"D3DDevice_GetBackBuffer", nullptr, [] { D3DSurface* s = nullptr; D3DDevice_GetBackBuffer(0, 0, out(s)); }},
        {"D3DDevice_GetDepthStencilSurface", nullptr,
         [] { D3DSurface* s = nullptr; D3DDevice_GetDepthStencilSurface(out(s)); }},
        {"D3DDevice_SetVerticalBlankCallback", nullptr, [] { D3DDevice_SetVerticalBlankCallback(0); }},
        {"D3DDevice_CreateVolumeTexture", nullptr,
         [] { D3DVolumeTexture* v = nullptr; D3DDevice_CreateVolumeTexture(4, 4, 4, 1, 0, 0x06, 0, out(v)); }},
        {"D3DDevice_CreateImageSurface", nullptr,
         [] { D3DSurface* s = nullptr; D3DDevice_CreateImageSurface(8, 8, 0x12, out(s)); }},
        {"D3DDevice_CreateVertexBuffer", nullptr,
         [] { D3DVertexBuffer* b = nullptr; D3DDevice_CreateVertexBuffer(64, 0, 0, 0, out(b)); }},
        {"D3DDevice_CreateIndexBuffer", nullptr,
         [] { D3DIndexBuffer* b = nullptr; D3DDevice_CreateIndexBuffer(64, 0, 0, 0, out(b)); }},
        {"D3DResource_Register", nullptr, [&w] { D3DResource_Register(resource(w.free_vb), 0); }},
        {"D3DTexture_GetSurfaceLevel", nullptr,
         [&w] { D3DSurface* s = nullptr; D3DTexture_GetSurfaceLevel(gp(w.texture), 0, out(s)); }},
        {"D3DTexture_LockRect", nullptr,
         [&w] { D3DLOCKED_RECT r{}; D3DTexture_LockRect(gp(w.texture), 0, g(&r), nullptr, 0); }},
        {"D3DSurface_LockRect", nullptr,
         [&w] { D3DLOCKED_RECT r{}; D3DSurface_LockRect(gp(w.level), g(&r), nullptr, 0); }},
        {"D3DVolumeTexture_LockBox", nullptr,
         [&w] { D3DLOCKED_BOX b{}; D3DVolumeTexture_LockBox(gp(w.volume), 0, g(&b), 0, 0); }},
        {"D3DVertexBuffer_Lock", nullptr,
         [&w] { BYTE* p = nullptr; D3DVertexBuffer_Lock(gp(w.free_vb), 0, 0, out(p), 0); }},
        {"D3DSurface_GetDesc", nullptr, [&w] { D3DSURFACE_DESC d{}; D3DSurface_GetDesc(gp(w.level), g(&d)); }},
        {"Get2DSurfaceDesc", nullptr,
         [&w] {
             D3DSURFACE_DESC d{};
             Get2DSurfaceDesc(gp(reinterpret_cast<D3DPixelContainer*>(w.texture)), 0, g(&d));
         }},
        {"D3DDevice_GetTile", nullptr, [] { D3DTILE t{}; D3DDevice_GetTile(0, g(&t)); }},
        {"D3DDevice_SetTile", nullptr, [] { const D3DTILE t{}; D3DDevice_SetTile(0, g(&t)); }},
        {"D3DDevice_CopyRects", nullptr,
         [&w] { D3DDevice_CopyRects(gp(w.image_a), nullptr, 0, gp(w.image_b), nullptr); }},
        JSRF_STATE_ROW(D3DDevice_SetRenderState_PSTextureModes),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_VertexBlend),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_FogColor),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_FillMode),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_BackFillMode),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_TwoSidedLighting),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_NormalizeNormals),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_ZEnable),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_StencilEnable),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_StencilFail),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_FrontFace),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_CullMode),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_TextureFactor),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_ZBias),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_LogicOp),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_EdgeAntiAlias),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_MultiSampleAntiAlias),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_MultiSampleMask),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_ShadowFunc),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_LineWidth),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_Dxt1NoiseEnable),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_YuvEnable),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_OcclusionCullEnable),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_StencilCullEnable),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_RopZCmpAlwaysRead),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_RopZRead),
        JSRF_STATE_ROW(D3DDevice_SetRenderState_DoNotCullUncompressed),
        {"D3DDevice_SetRenderState_Simple", nullptr, [] { D3DDevice_SetRenderState_Simple(0x0004035C, 1); }},
        {"D3DDevice_SetTextureState_TexCoordIndex", nullptr, [] { D3DDevice_SetTextureState_TexCoordIndex(0, 0); }},
        {"D3DDevice_SetTextureState_BumpEnv", nullptr, [] { D3DDevice_SetTextureState_BumpEnv(0, 22, 0); }},
        {"D3DDevice_SetTextureState_BorderColor", nullptr, [] { D3DDevice_SetTextureState_BorderColor(0, 0); }},
        {"D3DDevice_SetTextureState_ColorKeyColor", nullptr, [] { D3DDevice_SetTextureState_ColorKeyColor(0, 0); }},
        {"D3DDevice_GetTransform", nullptr, [] { D3DMATRIX m{}; D3DDevice_GetTransform(6, g(&m)); }},
        {"D3DDevice_SetGammaRamp", nullptr, [] { const D3DGAMMARAMP r{}; D3DDevice_SetGammaRamp(0, g(&r)); }},
        {"D3DDevice_GetGammaRamp", nullptr, [] { D3DGAMMARAMP r{}; D3DDevice_GetGammaRamp(g(&r)); }},
        {"D3DDevice_GetTexture2", nullptr, [] { D3DBaseTexture* t = nullptr; D3DDevice_GetTexture2(1, out(t)); }},
        {"D3DDevice_SetShaderConstantMode", nullptr, [] { D3DDevice_SetShaderConstantMode(0); }},
        {"D3DDevice_CreateVertexShader", nullptr, [] { create_vertex_shader(); }},
        {"D3DDevice_SetVertexShader", nullptr, [&w] { D3DDevice_SetVertexShader(w.vertex_shader); }},
        {"D3DDevice_CreatePixelShader", nullptr, [] { create_pixel_shader(); }},
        {"D3DDevice_DeletePixelShader", nullptr, [] { D3DDevice_DeletePixelShader(create_pixel_shader()); }},
        {"D3DDevice_SetPixelShader", nullptr, [&w] { D3DDevice_SetPixelShader(w.pixel_shader); }},
        {"D3DDevice_SetPixelShaderConstant", nullptr,
         [] { const float c[4] = {1, 2, 3, 4}; D3DDevice_SetPixelShaderConstant(0, g_as<float>(c), 1); }},
        {"D3DDevice_Begin", nullptr, [] { D3DDevice_Begin(5); }},
        {"D3DDevice_SetVertexData2f", nullptr, [] { D3DDevice_SetVertexData2f(9, 0.5f, 0.5f); }},
        {"D3DDevice_SetVertexData4f", nullptr, [] { D3DDevice_SetVertexData4f(-1, 1, 2, 0.5f, 1); }},
    };
}

#undef JSRF_STATE_ROW

// ---- Front-and-packet rows (Direct3D_CreateDevice is checked on its own: it makes the device the others need) ----

struct PacketWorld {
    D3DSurface* back = nullptr;
    D3DSurface* depth = nullptr;
    D3DTexture* target_texture = nullptr;   // a linear texture whose level 0 is an off-screen target
    D3DSurface* target = nullptr;
    D3DTexture* texture = nullptr;          // made for the Release row
    DWORD vertex_shader = 0;
};

std::vector<Driver> packet_drivers(PacketWorld& w) {
    return {
        {"D3DDevice_Reset", nullptr,
         [] {
             D3DPRESENT_PARAMETERS same = jsrf_present_parameters();
             D3DDevice_Reset(g(&same));   // SetRenderTarget and a Z + stencil Clear
         }},
        {"D3DResource_Release",
         [&w] { REQUIRE(D3DDevice_CreateTexture(8, 8, 1, 0, 0x06, 0, out(w.texture)) == kS_OK); },
         [&w] { D3DResource_Release(resource(w.texture)); }},   // the last reference: the rhi texture is destroyed
        {"D3DDevice_Clear", nullptr, [] { D3DDevice_Clear(0, nullptr, 0x1, 0, 1.0f, 0); }},
        {"D3DDevice_SetRenderTarget", nullptr, [&w] { D3DDevice_SetRenderTarget(gp(w.back), gp(w.depth)); }},
        {"D3DDevice_SetTransform", nullptr, [] { D3DMATRIX m{}; D3DDevice_SetTransform(6, g(&m)); }},
        {"D3DDevice_SetMaterial", nullptr, [] { D3DMATERIAL8 m{}; D3DDevice_SetMaterial(g(&m)); }},
        {"D3DDevice_SetLight", nullptr, [] { D3DLIGHT8 l{}; l.Type = 3; D3DDevice_SetLight(0, g(&l)); }},
        {"D3DDevice_LightEnable", nullptr, [] { D3DDevice_LightEnable(0, 1); }},
        {"D3DDevice_SetViewport", nullptr,
         [] { const D3DVIEWPORT8 vp{0, 0, 320, 240, 0, 1}; D3DDevice_SetViewport(g(&vp)); }},
        {"D3DDevice_DeleteVertexShader", [&w] { w.vertex_shader = create_vertex_shader(); },
         [&w] { D3DDevice_DeleteVertexShader(w.vertex_shader); }},
        {"D3DDevice_SetVertexShaderConstant", nullptr,
         [] { const float c[4] = {1, 2, 3, 4}; D3DDevice_SetVertexShaderConstant(0, g_as<float>(c), 1); }},
        {"D3DDevice_DrawVertices",
         [] {
             D3DDevice_SetStreamSource(0, gp(vertex_buffer_with_quad()), sizeof(ColorVertex));
             D3DDevice_SetVertexShader(0x042);   // XYZ | DIFFUSE
         },
         [] { D3DDevice_DrawVertices(5, 0, 3); }},
        {"D3DDevice_DrawIndexedVertices", nullptr,
         [] { D3DDevice_DrawIndexedVertices(5, 6, g_as<uint16_t>(kQuadIndices)); }},
        {"D3DDevice_DrawVerticesUP", nullptr,
         [] { D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(kQuad), sizeof(ColorVertex)); }},
        {"D3DDevice_DrawIndexedVerticesUP", nullptr,
         [] {
             D3DDevice_DrawIndexedVerticesUP(5, 6, g_as<uint16_t>(kQuadIndices), g_as<BYTE>(kQuad),
                                             sizeof(ColorVertex));
         }},
        {"D3DDevice_End",
         [] {
             D3DDevice_SetVertexShader(0x1C4);   // XYZRHW | DIFFUSE | SPECULAR | TEX1, the game's immediate FVF
             D3DDevice_Begin(5);
             for (int i = 0; i < 3; ++i) D3DDevice_SetVertexData4f(-1, float(i) * 8, float(i & 1) * 8, 0.5f, 1.0f);
         },
         [] { D3DDevice_End(); }},
        {"D3DDevice_CreateTexture", nullptr,
         [] { D3DTexture* t = nullptr; D3DDevice_CreateTexture(8, 8, 1, 0, 0x06, 0, out(t)); }},
        // 0x0018E8A0 re-runs SetRenderTarget when the back buffer is bound, 0x0018E8D0 when an off-screen target is.
        {"D3DDevice_SetRenderState_MultiSampleMode", [&w] { D3DDevice_SetRenderTarget(gp(w.back), gp(w.depth)); },
         [] { D3DDevice_SetRenderState_MultiSampleMode(0); }},
        {"D3DDevice_SetRenderState_MultiSampleRenderTargetMode",
         [&w] { REQUIRE(D3DDevice_SetRenderTarget(gp(w.target), nullptr) == kS_OK); },
         [&w] {
             D3DDevice_SetRenderState_MultiSampleRenderTargetMode(0);
             D3DDevice_SetRenderTarget(gp(w.back), gp(w.depth));
         }},
        {"D3DDevice_SetTexture",
         [] {
             D3DTexture* t = nullptr;
             REQUIRE(D3DDevice_CreateTexture(8, 8, 1, 0, 0x06, 0, out(t)) == kS_OK);
             D3DDevice_SetTexture(0, gp(t));
             D3DResource_Release(resource(t));   // the stage's reference is the last
         },
         [] { D3DDevice_SetTexture(0, nullptr); }},
        {"D3DDevice_SetStreamSource",
         [] {
             D3DVertexBuffer* vb = vertex_buffer_with_quad();
             render_target_on(vb->Data);
             D3DDevice_SetStreamSource(0, gp(vb), sizeof(ColorVertex));
             D3DResource_Release(resource(vb));
         },
         [] { D3DDevice_SetStreamSource(0, nullptr, 0); }},   // the buffer goes, and the target on its memory
        {"D3DDevice_SetIndices",
         [] {
             D3DIndexBuffer* ib = nullptr;
             REQUIRE(D3DDevice_CreateIndexBuffer(2048, 0, 0, 0, out(ib)) == kS_OK);
             render_target_on(ib->Data);
             D3DDevice_SetIndices(gp(ib), 0);
             D3DResource_Release(resource(ib));
         },
         [] { D3DDevice_SetIndices(nullptr, 0); }},
        {"D3DDevice_Swap", nullptr, [] { D3DDevice_Swap(0); }},
    };
}

PacketWorld make_packet_world() {
    PacketWorld w;
    D3DDevice_GetBackBuffer(0, 0, out(w.back));
    D3DDevice_GetDepthStencilSurface(out(w.depth));
    REQUIRE(D3DDevice_CreateTexture(32, 32, 1, 0, 0x12, 0, out(w.target_texture)) == kS_OK);   // LIN_A8R8G8B8
    REQUIRE(D3DTexture_GetSurfaceLevel(gp(w.target_texture), 0, out(w.target)) == kS_OK);
    D3DDevice_Clear(0, nullptr, 0x1, 0, 1.0f, 0);
    return w;
}

std::set<std::string> rows_of(RowClass c) {
    std::set<std::string> names;
    for (const xkrnl::XdkReplacement& row : replacements())
        if (replacement_class(row.name) == c) names.insert(row.name);
    return names;
}

std::set<std::string> names_of(const std::vector<Driver>& drivers) {
    std::set<std::string> names;
    for (const Driver& d : drivers) names.insert(d.name);
    return names;
}

}  // namespace

TEST_CASE("M18-D4.1: every front-only row sends no packet, even one step from a path that would") {
    D3dFixture f;
    create_jsrf_device();
    FrontOnlyWorld w = make_front_only_world();
    const std::vector<Driver> drivers = front_only_drivers(w);
    CHECK(names_of(drivers) == rows_of(RowClass::FrontOnly));   // a driver for every front-only row, and only those
    for (const Driver& d : drivers) {
        INFO(d.name);
        if (d.setup) d.setup();
        const uint64_t before = packets();
        d.call();
        CHECK(packets() == before);
    }
}

TEST_CASE("M18-D4.1: every front-and-packet row sends a packet on its path, CreateDevice first") {
    D3dFixture f;
    create_jsrf_device();
    // Direct3D_CreateDevice: the device's parameters, and the default state's transforms and viewport.
    CHECK(packets() > 0);
    PacketWorld w = make_packet_world();
    const std::vector<Driver> drivers = packet_drivers(w);
    std::set<std::string> covered = names_of(drivers);
    covered.insert("Direct3D_CreateDevice");
    CHECK(covered == rows_of(RowClass::FrontAndPacket));
    for (const Driver& d : drivers) {
        INFO(d.name);
        if (d.setup) d.setup();
        const uint64_t before = packets();
        d.call();
        CHECK(packets() > before);
    }
}

TEST_CASE("M18-D4.1: only the vblank wait and the raster status are exempt from the entry check") {
    CHECK(rows_of(RowClass::Exempt) == std::set<std::string>{"D3DDevice_BlockUntilVerticalBlank", "d3d__FUN_0018D660"});
    CHECK(rows_of(RowClass::FrontOnly).size() + rows_of(RowClass::FrontAndPacket).size() + 2 == replacements().size());
}
