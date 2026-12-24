// MUSASHI/DeviceLights.cpp: the assembly against jet2/port/engine/DeviceLights.cpp.
//
// IsSphereInLightRange is static in the original, so it is reached through CDeviceLights::UpdateLightsForSphere (C++
// in the original), whose D3DDevice_LightEnable calls show what it answered. TransformVertex is MASM in another unit,
// so a stand-in is defined here that both versions call.
#include "asm_diff.h"

#include "MUSASHI/MGameGL.hpp"

namespace engine_under_test {
BOOL __cdecl IsSphereInLightRange(D3DLIGHT8 * light, D3DVECTOR4 * sphere);
UINT __fastcall ClassifySphere(D3DVECTOR4 * sphere);
UINT __fastcall IsPointInView(D3DVECTOR4 * point);
UINT __stdcall SphereVisibilityImpl(D3DVECTOR4 * sphere);
UINT __stdcall WorldSphereVisibilityImpl(D3DVECTOR4 * sphere);
UINT __stdcall PointVisibilityImpl(D3DVECTOR4 * point);
UINT __stdcall WorldPointVisibilityImpl(D3DVECTOR4 * point);
void __stdcall projectHomogeneousImpl(float * out, D3DVECTOR * v);
void __stdcall UnprojectHomogeneousImpl(float * out, float * position, float size);
void __fastcall transpose(D3DMATRIX * mat);
}

// Globals of other units that the original names.
float g_someMin;
float g_someMax;

using namespace asm_diff;

// --- the stand-in for MatrixStack.asm's TransformVertex: a translation, writing x, y and z only ---
static float g_translation[3];

extern "C" __attribute__((used, noinline)) void __cdecl standInTransform(float * out, const float * v) {
    float x = g_translation[0], y = g_translation[1], z = g_translation[2];
    if (v != NULL) {
        x += v[0];
        y += v[1];
        z += v[2];
    }
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

// The real one keeps ECX and EDX, and WorldSphereVisibility reads both after the call.
__declspec(naked) void __fastcall TransformVertex(float * out, float * v) {
    __asm {
        push ecx
        push edx
        push edx
        push ecx
        call standInTransform
        add esp, 8
        pop edx
        pop ecx
        ret
    }
}

// --- the stand-in for the device: records the last call ---
static DWORD g_enabledLight;
static BOOL g_enabledValue;

HRESULT WINAPI D3DDevice_LightEnable(DWORD index, BOOL enable) {
    g_enabledLight = index;
    g_enabledValue = enable;
    return 0;
}

// Edge values: small integers (so that both sides of a comparison are often equal), signed zeros, infinities and a
// NaN, among ordinary random floats.
static float edge_value() {
    const uint32_t pick = next_bits() % 16;
    if (pick == 0) return 0.0f;
    if (pick == 1) return -0.0f;
    // x86's default NaN (0xFFC00000, what inf * 0 makes) is the only NaN used: with two different NaN payloads the
    // product keeps the first operand's, and the C++ compiler may swap the operands of a multiplication.
    if (pick == 2) return -__builtin_nanf("");
    if (pick == 3) return (next_bits() & 1) ? __builtin_inff() : -__builtin_inff();
    if (pick < 10) return (float)((int)(next_bits() % 9) - 4);
    return next_float(10.0f);
}

static void fill_edges(float * values, int count) {
    for (int i = 0; i < count; i++) values[i] = edge_value();
}

static void randomise_view() {
    fill_edges(&g_viewVolume[0][0], 8);
    g_someMin = edge_value();
    g_someMax = edge_value();
    fill_edges(g_translation, 3);
}

static int g_results[3];   // how often each visibility answer came up (all three branches must be hit)

static void check_uint(const char * what, UINT original, UINT rewritten, int trial) {
    expect_same(what, &original, &rewritten, sizeof original, trial);
    if (original < 3) g_results[original]++;
}

static void test_visibility(CMGameGL * gameGL, int trial) {
    randomise_view();
    D3DVECTOR4 sphere;
    fill_edges(&sphere.x, 4);

    check_uint("ClassifySphere", ClassifySphere(&sphere), engine_under_test::ClassifySphere(&sphere), trial);
    check_uint("IsPointInView", IsPointInView(&sphere), engine_under_test::IsPointInView(&sphere), trial);
    check_uint("SphereVisibility", gameGL->CMGameGL::SphereVisibility(&sphere),
               engine_under_test::SphereVisibilityImpl(&sphere), trial);
    check_uint("PointVisibility", gameGL->CMGameGL::PointVisibility(&sphere),
               engine_under_test::PointVisibilityImpl(&sphere), trial);

    // the world versions write their global: both start from the same value
    D3DVECTOR4 start, after_original, after_rewritten;
    fill_edges(&start.x, 4);

    g_viewSphere = start;
    const UINT world_original = gameGL->CMGameGL::WorldSphereVisibility(&sphere);
    after_original = g_viewSphere;
    g_viewSphere = start;
    const UINT world_rewritten = engine_under_test::WorldSphereVisibilityImpl(&sphere);
    after_rewritten = g_viewSphere;
    check_uint("WorldSphereVisibility", world_original, world_rewritten, trial);
    expect_same("g_viewSphere", &after_original, &after_rewritten, sizeof start, trial);

    // the input is the output global
    g_viewSphere = sphere;
    const UINT alias_original = gameGL->CMGameGL::WorldSphereVisibility(&g_viewSphere);
    after_original = g_viewSphere;
    g_viewSphere = sphere;
    const UINT alias_rewritten = engine_under_test::WorldSphereVisibilityImpl(&g_viewSphere);
    after_rewritten = g_viewSphere;
    check_uint("WorldSphereVisibility aliased", alias_original, alias_rewritten, trial);
    expect_same("g_viewSphere aliased", &after_original, &after_rewritten, sizeof start, trial);

    g_viewPoint = start;
    const UINT point_original = gameGL->CMGameGL::WorldPointVisibility(&sphere);
    after_original = g_viewPoint;
    g_viewPoint = start;
    const UINT point_rewritten = engine_under_test::WorldPointVisibilityImpl(&sphere);
    after_rewritten = g_viewPoint;
    check_uint("WorldPointVisibility", point_original, point_rewritten, trial);
    expect_same("g_viewPoint", &after_original, &after_rewritten, sizeof start, trial);

    g_viewPoint = sphere;
    const UINT point_alias_original = gameGL->CMGameGL::WorldPointVisibility(&g_viewPoint);
    after_original = g_viewPoint;
    g_viewPoint = sphere;
    const UINT point_alias_rewritten = engine_under_test::WorldPointVisibilityImpl(&g_viewPoint);
    after_rewritten = g_viewPoint;
    check_uint("WorldPointVisibility aliased", point_alias_original, point_alias_rewritten, trial);
    expect_same("g_viewPoint aliased", &after_original, &after_rewritten, sizeof start, trial);
}

static int g_inRange[2];

static void test_light_range(CDeviceLights * lights, int trial) {
    LightSlot slot;
    memset(&slot, 0, sizeof slot);
    slot.index = next_bits() % 8;
    slot.light.Position.x = edge_value();
    slot.light.Position.y = edge_value();
    slot.light.Position.z = edge_value();
    slot.light.Range = edge_value();
    D3DVECTOR4 sphere;
    fill_edges(&sphere.x, 4);

    LightSlot * list[2] = {&slot, NULL};
    g_pointLightList = list;
    g_enabledValue = -1;
    const int count = lights->CDeviceLights::UpdateLightsForSphere(&sphere);
    g_pointLightList = NULL;

    const BOOL original = g_enabledValue;
    const BOOL rewritten = engine_under_test::IsSphereInLightRange(&slot.light, &sphere);
    expect_same("IsSphereInLightRange", &original, &rewritten, sizeof original, trial);
    if (count != original || g_enabledLight != slot.index + 1) {
        if (g_failures++ < 10) printf("FAIL UpdateLightsForSphere stand-in (trial %d)\n", trial);
    }
    if (original == 0 || original == 1) g_inRange[original]++;
}

static void set_screen_scales() {
    g_someHomogeneousScalingFactorX = edge_value();
    g_viewportCentreX = edge_value();
    g_someHomogeneousScalingFactorY = edge_value();
    g_viewportCentreY = edge_value();
}

static void test_projection(CMGameGL * gameGL, int trial) {
    set_screen_scales();
    float in[3];
    fill_edges(in, 3);
    const float size = edge_value();

    float a[3] = {1, 2, 3}, b[3] = {1, 2, 3};
    gameGL->CMGameGL::projectHomogeneous(a, (D3DVECTOR *)in);
    engine_under_test::projectHomogeneousImpl(b, (D3DVECTOR *)in);
    expect_same("projectHomogeneous", a, b, sizeof a, trial);

    memcpy(a, in, sizeof a);
    memcpy(b, in, sizeof b);
    gameGL->CMGameGL::projectHomogeneous(a, (D3DVECTOR *)a);
    engine_under_test::projectHomogeneousImpl(b, (D3DVECTOR *)b);
    expect_same("projectHomogeneous in place", a, b, sizeof a, trial);

    float c[3] = {4, 5, 6}, d[3] = {4, 5, 6};
    gameGL->CMGameGL::UnprojectHomogeneous(c, in, size);
    engine_under_test::UnprojectHomogeneousImpl(d, in, size);
    expect_same("UnprojectHomogeneous", c, d, sizeof c, trial);

    memcpy(c, in, sizeof c);
    memcpy(d, in, sizeof d);
    gameGL->CMGameGL::UnprojectHomogeneous(c, c, size);
    engine_under_test::UnprojectHomogeneousImpl(d, d, size);
    expect_same("UnprojectHomogeneous in place", c, d, sizeof c, trial);
}

static void test_transpose(int trial) {
    D3DMATRIX a, b;
    float * cells = &a._11;
    for (int i = 0; i < 16; i++) {
        const uint32_t bits = next_bits();   // any pattern, signalling NaNs included
        memcpy(&cells[i], &bits, sizeof bits);
    }
    b = a;
    transpose(&a);
    engine_under_test::transpose(&b);
    expect_same("transpose", &a, &b, sizeof a, trial);
}

int main() {
    // The original reads the four screen values as one block (offset from the first), as they are in the game.
    if (&g_viewportCentreX != &g_someHomogeneousScalingFactorX + 1 ||
        &g_someHomogeneousScalingFactorY != &g_someHomogeneousScalingFactorX + 2 ||
        &g_viewportCentreY != &g_someHomogeneousScalingFactorX + 3) {
        printf("FAILED DeviceLights: the screen scales are not contiguous in this build\n");
        return 1;
    }
    // None of the six methods reads `this`; qualified calls go straight to them without a vtable.
    static char game_storage[sizeof(CMGameGL)];
    static char lights_storage[sizeof(CDeviceLights)];
    CMGameGL * gameGL = (CMGameGL *)game_storage;
    CDeviceLights * lights = (CDeviceLights *)lights_storage;

    for (int trial = 0; trial < 200000; trial++) {
        test_visibility(gameGL, trial);
        test_light_range(lights, trial);
        test_projection(gameGL, trial);
        test_transpose(trial);
    }
    printf("visibility answers 0/1/2: %d %d %d; light range no/yes: %d %d\n", g_results[0], g_results[1],
           g_results[2], g_inRange[0], g_inRange[1]);
    return finish("DeviceLights");
}
