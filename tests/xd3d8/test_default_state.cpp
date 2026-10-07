// The D3D default state at CreateDevice only, as Reset keeps the state (spec M3b-D7, §4.3; facts §5: what
// 0x001919C0 does).
#include <doctest/doctest.h>

#include <cstring>

#include "d3d_fixture.h"
#include "frame_builder.h"

using namespace xd3d8;

namespace {

constexpr uint32_t kRenderStates = 0x0019E0E0;   // D3D_g_RenderState
constexpr uint32_t kStageStates = 0x0019DEE0;    // D3D_g_DeferredTextureState, 0x80 bytes per stage

uint32_t render_slot(const D3dFixture& f, uint32_t state) { return f.shadow(kRenderStates + state * 4); }
uint32_t stage_slot(const D3dFixture& f, uint32_t stage, uint32_t t) { return f.shadow(kStageStates + stage * 0x80 + t * 4); }

uint32_t float_bits(float v) {
    uint32_t bits;
    std::memcpy(&bits, &v, 4);
    return bits;
}

// Table contents that tell entries apart: the "identity" holds 1..16, stage byte t holds 0x40 + t and render state s
// holds 0x00A00000 + s, so every slot shows which table entry reached it.
void fill_sentinel_tables(D3dFixture& f) {
    for (uint32_t i = 0; i < 16; ++i) {
        const uint32_t bits = float_bits(float(i + 1));
        std::memcpy(&f.d3d_tables[0x0019A170 + i * 4 - kD3DTablesBase], &bits, 4);
    }
    for (uint32_t t = 0; t < 32; ++t) f.d3d_tables[0x0019A5A0 + t - kD3DTablesBase] = uint8_t(0x40 + t);
    for (uint32_t s = 57; s <= 145; ++s) {
        const uint32_t v = 0x00A00000 + s;
        std::memcpy(&f.d3d_tables[0x0019A5C0 + (s - 57) * 4 - kD3DTablesBase], &v, 4);
    }
}

}  // namespace

TEST_CASE("CreateDevice loads render states 57-145 from the dword table, skipping SWAPFILTER and MULTISAMPLEMODE") {
    D3dFixture f;
    fill_sentinel_tables(f);
    create_jsrf_device();
    for (uint32_t s = 57; s <= 145; ++s) {
        INFO("state " << s);
        if (s >= 77 && s <= 81) continue;                       // rewritten by ZBias (state 130), checked below
        if (s == 116 || s == 135) CHECK(render_slot(f, s) == 0);   // skipped: the slots keep what they held
        else if (s == 124) CHECK(render_slot(f, s) == 1);       // ZENABLE: the auto depth surface exists
        else CHECK(render_slot(f, s) == 0x00A00000 + s);
    }
    // ZBias (0x0018EE10) ran with its table value: state 0x4D = -(float)v * 0.25, 0x4E = -(float)v, 0x4F-0x51 = v != 0.
    const float zbias = float(0x00A00000u + 130);
    CHECK(render_slot(f, 77) == float_bits(-zbias * 0.25f));
    CHECK(render_slot(f, 78) == float_bits(-zbias));
    for (uint32_t s = 79; s <= 81; ++s) CHECK(render_slot(f, s) == 1);
    // States from 117 on went through their setters, which also record into the state block.
    CHECK(detail::device().state.complex.at(0x0019E2E0) == 0x00A00000u + 128);   // CULLMODE
}

TEST_CASE("CreateDevice loads every stage from the byte table, then TEXCOORDINDEX = stage and stage 0's two ops") {
    D3dFixture f;
    fill_sentinel_tables(f);
    create_jsrf_device();
    for (uint32_t stage = 0; stage < 4; ++stage) {
        for (uint32_t t = 0; t < 31; ++t) {
            INFO("stage " << stage << " state " << t);
            uint32_t expected = 0x40 + t;
            if (t == 28) expected = stage;                        // TEXCOORDINDEX = stage
            if (stage == 0 && t == 12) expected = 4;              // COLOROP MODULATE
            if (stage == 0 && t == 16) expected = 2;              // ALPHAOP SELECTARG1
            CHECK(stage_slot(f, stage, t) == expected);
        }
        CHECK(stage_slot(f, stage, 31) == 0);                    // state 31 is ignored by 0x0018F270
    }
}

TEST_CASE("CreateDevice sets all ten transforms from the table's identity and a whole-target viewport") {
    D3dFixture f;
    fill_sentinel_tables(f);
    create_jsrf_device();
    for (uint32_t t = 0; t < 10; ++t) {
        const D3DMATRIX& m = detail::device().state.transforms[t];
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) CHECK(m.m[r][c] == float(r * 4 + c + 1));
    }
    const D3DVIEWPORT8& vp = detail::device().state.viewport;
    CHECK(vp.X == 0);
    CHECK(vp.Y == 0);
    CHECK(vp.Width == 640);
    CHECK(vp.Height == 480);
    CHECK(vp.MinZ == 0.0f);
    CHECK(vp.MaxZ == 1.0f);
}

TEST_CASE("without an auto depth surface ZENABLE defaults to 0") {
    D3dFixture f;
    D3DPRESENT_PARAMETERS p = jsrf_present_parameters();
    p.EnableAutoDepthStencil = 0;
    xmem::GuestAddr device = 0;
    REQUIRE(Direct3D_CreateDevice(0, 1, 0, 0x40, g(&p), g(&device)) == kS_OK);
    CHECK(render_slot(f, 124) == 0);
}

TEST_CASE("Reset keeps the render and stage state, resets the viewport and clears Z and stencil (0x0018D040)") {
    // D3DDevice_Reset (0x0018D040) frees and re-creates the frame buffers, then calls SetRenderTarget(device+0x207C,
    // device+0x2088) and Clear(0, NULL, 3, 0, 1.0, 0). It never runs 0x001919C0 (whose only caller is 0x00192090,
    // Direct3D_CreateDevice's init), so the state the game set survives.
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_SetRenderState_CullMode(0);
    f.set_render_state(59, 1);                  // ALPHABLENDENABLE
    f.set_stage_state(0, 12, 2);                // stage 0 COLOROP SELECTARG1
    const D3DVIEWPORT8 small{10, 20, 300, 200, 0.25f, 0.75f};
    D3DDevice_SetViewport(g(&small));
    D3DPRESENT_PARAMETERS same = jsrf_present_parameters();
    REQUIRE(D3DDevice_Reset(g(&same)) == kS_OK);
    CHECK(render_slot(f, 128) == 0);            // CULLMODE
    CHECK(render_slot(f, 59) == 1);
    CHECK(stage_slot(f, 0, 12) == 2);
    const D3DVIEWPORT8& vp = detail::device().state.viewport;   // SetRenderTarget resets it to the whole target
    CHECK(vp.X == 0);
    CHECK(vp.Y == 0);
    CHECK(vp.Width == 640);
    CHECK(vp.Height == 480);
    CHECK(vp.MinZ == 0.0f);
    CHECK(vp.MaxZ == 1.0f);
    // Clear(0, NULL, 3, 0, 1.0, 0): a Z + stencil clear in the frame being recorded, no colour clear.
    REQUIRE(detail::frame().clears().size() == 1);
    const rhi::ClearOp& clear = detail::frame().clears()[0];
    CHECK_FALSE(clear.color);
    CHECK(clear.depth);
    CHECK(clear.z == 1.0f);
    CHECK(clear.stencil);
    CHECK(clear.s == 0);
}
