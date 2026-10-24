// The back's copy of the device state production reads (spec M18-D4.1; plan Task T2.2): the setters keep it equal to
// the StateBlock fields it mirrors, and the vertex constants, which only production reads, live there alone.
#include <doctest/doctest.h>

#include <array>
#include <cstring>

#include <xd3d8_back/back_log.h>
#include <xd3d8_back/fixed_function.h>
#include <xd3d8_back/shadow_view.h>

#include "d3d_fixture.h"

using namespace xd3d8;

namespace {

bool same_bytes(const void* a, const void* b, size_t n) {
    return std::memcmp(a, b, n) == 0;
}

}  // namespace

TEST_CASE("M18-D4.1: BackState's constant generation moves exactly when a write changes bytes") {
    detail::BackState s;
    const float rows[2][4] = {{1, 2, 3, 4}, {5, 6, 7, 8}};
    CHECK(s.vs_constant_generation == 0);
    REQUIRE(s.write_vs_constants(10, rows, 2));
    CHECK(s.vs_constant_generation == 1);
    REQUIRE(s.write_vs_constants(10, rows, 2));   // the same bytes again
    CHECK(s.vs_constant_generation == 1);
    REQUIRE(s.write_vs_constants(11, rows, 1));   // row 11 now differs
    CHECK(s.vs_constant_generation == 2);
    CHECK(s.vs_constants[11][0] == 1.0f);
    CHECK_FALSE(s.write_vs_constants(191, rows, 2));   // past c95: refused, nothing changed
    CHECK(s.vs_constant_generation == 2);
    REQUIRE(s.write_vs_constants(0, nullptr, 0));      // an empty write changes nothing
    CHECK(s.vs_constant_generation == 2);
}

TEST_CASE("M18-D4.1: after the setters, BackState holds what the StateBlock fields it mirrors hold") {
    D3dFixture f;
    create_jsrf_device();
    D3DMATRIX world{};
    for (int i = 0; i < 16; ++i) world.m[i / 4][i % 4] = float(i) * 0.5f + 1.0f;
    D3DDevice_SetTransform(6, g(&world));   // WORLD0
    D3DMATERIAL8 material{};
    material.Diffuse = {0.25f, 0.5f, 0.75f, 1.0f};
    material.Power = 3.0f;
    D3DDevice_SetMaterial(g(&material));
    D3DLIGHT8 light{};
    light.Type = 3;
    light.Direction = {0, 0, 1};
    D3DDevice_SetLight(2, g(&light));
    D3DDevice_LightEnable(2, 1);
    D3DDevice_LightEnable(5, 0);   // an enable state for a light never set
    const D3DVIEWPORT8 vp{10, 20, 300, 200, 0.1f, 0.9f};
    D3DDevice_SetViewport(g(&vp));
    const float constant[4] = {9, 8, 7, 6};
    D3DDevice_SetVertexShaderConstant(-37, g_as<float>(constant), 1);

    const detail::Device& d = detail::device();
    for (size_t t = 0; t < d.state.transforms.size(); ++t)
        CHECK(same_bytes(&d.back_recorder.state().transforms[t], &d.state.transforms[t], sizeof(D3DMATRIX)));
    CHECK(same_bytes(&d.back_recorder.state().material, &d.state.material, sizeof(D3DMATERIAL8)));
    REQUIRE(d.back_recorder.state().lights.size() == d.state.lights.size());
    for (const auto& [index, slot] : d.state.lights) {
        CAPTURE(index);
        REQUIRE(d.back_recorder.state().lights.count(index) == 1);
        CHECK(d.back_recorder.state().lights.at(index).enabled == slot.enabled);
        CHECK(same_bytes(&d.back_recorder.state().lights.at(index).light, &slot.light, sizeof(D3DLIGHT8)));
    }
    CHECK(same_bytes(&d.back_recorder.state().viewport, &d.state.viewport, sizeof(D3DVIEWPORT8)));
    CHECK(d.back_recorder.state().multisample_type == d.params.MultiSampleType);
    CHECK(d.back_recorder.state().vs_constants[-37 + 96][0] == 9.0f);
    CHECK(d.back_recorder.state().vs_constant_generation > 0);
}

TEST_CASE("M22: fixed_function_program's matrix products follow WORLD0, VIEW and PROJECTION, memoized by their bytes") {
    // The memo must never serve a product of other matrices: change each input in turn, write `transforms` directly (as a
    // test or a setter may), and compare every result with the products multiply() gives.
    detail::BackState s;
    std::array<uint8_t, detail::kSnapshotBytes> snapshot{};
    const detail::ShadowView shadows(snapshot.data());
    const detail::BackLog log;
    const auto matrix = [](float seed) {
        D3DMATRIX m{};
        for (int i = 0; i < 16; ++i) m.m[i / 4][i % 4] = seed + float(i) * 0.25f - (i == 5 ? 3.0f : 0.0f);
        return m;
    };
    const auto check = [&](const char* what) {
        INFO(what);
        rhi::ProgramKey key;
        rhi::VertexUniforms u{};
        detail::fixed_function_program(shadows, s, 0x142, key, u, log);
        D3DMATRIX wv, wvp;
        detail::multiply(s.transforms[6], s.transforms[0], wv);
        detail::multiply(wv, s.transforms[1], wvp);
        CHECK(same_bytes(u.world_view, wv.m, sizeof wv.m));
        CHECK(same_bytes(u.world_view_proj, wvp.m, sizeof wvp.m));
    };
    s.transforms[6] = matrix(1.0f);
    s.transforms[0] = matrix(2.0f);
    s.transforms[1] = matrix(3.0f);
    check("first");
    check("again, from the memo");
    s.transforms[6] = matrix(4.0f);
    check("a new world matrix");
    s.transforms[0] = matrix(5.0f);
    check("a new view matrix");
    s.transforms[1] = matrix(6.0f);
    check("a new projection matrix");
    s.transforms[1].m[3][3] = -0.0f;   // one byte pattern changes (-0.0 against 0.0 would compare equal as floats)
    check("a sign-bit change");
    s.transforms[1].m[3][3] = 0.0f;
    check("and back");
}
