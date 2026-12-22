// MUSASHI/SseHelpers.cpp's assembly functions (0x00186950-0x00186B80) in C++: the vector and colour helpers of the
// graphics library. Each comment gives the assembly's order of operations, which the C++ keeps.
#include "engine.h"

#include "MUSASHI/SseHelpers.hpp"
#include "MUSASHI/MGameGL.hpp"
#include "MUSASHI/GraphicsInitialize.hpp"

JET2_ENGINE_BEGIN

// 0x00186950. out = u * v, component by component. All three products are made before the first store, so out may
// be u or v.
D3DVECTOR * __fastcall elementMul(D3DVECTOR * out, D3DVECTOR * u, D3DVECTOR * v) {
    const float x = u->x * v->x;
    const float y = u->y * v->y;
    const float z = u->z * v->z;
    out->x = x;
    out->y = y;
    out->z = z;
    return v;   // EAX is left holding v (mov eax, [esp+4]); no caller is known to read it
}

// 0x00186990. out = a * b + c, component by component (MULSS, then ADDSS: two rounded operations, never fused).
void __fastcall ElementMulAdd(float * out, float * a, float * b, float * c) {
    const float x = a[0] * b[0] + c[0];
    const float y = a[1] * b[1] + c[1];
    const float z = a[2] * b[2] + c[2];
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

// 0x001869E0. A packed colour as three floats, from 0 to a little under 1: RCPSS's estimate of 1/255 is too small.
void __fastcall unpack3(D3DVECTOR * out, UINT packed) {
    const float scale = engine::reciprocal_estimate(255.0f);
    out->x = (float)(int)((packed >> 16) & 0xFF) * scale;
    out->y = (float)(int)((packed >> 8) & 0xFF) * scale;
    out->z = (float)(int)(packed & 0xFF) * scale;
}

// 0x00186A30. The same with alpha (the top byte) as the fourth component.
void __fastcall unpack4(D3DVECTOR4 * out, UINT packed) {
    const float scale = engine::reciprocal_estimate(255.0f);
    float * components = (float *)out;
    components[0] = (float)(int)((packed >> 16) & 0xFF) * scale;
    components[1] = (float)(int)((packed >> 8) & 0xFF) * scale;
    components[2] = (float)(int)(packed & 0xFF) * scale;
    components[3] = (float)(int)(packed >> 24) * scale;
}

// 0x00186A90. The reciprocal estimate of x, stored in the first scratch cell and returned from it.
float __cdecl ReciprocalEstimate(float x) {
    g_floatResults[0] = engine::reciprocal_estimate(x);
    return g_floatResults[0];
}

// 0x00186AB0. x to the power exponent. The assembly computes 2^(exponent * log2 x) on the x87 (FYL2X, F2XM1,
// FSCALE) at its 64-bit precision; pow in double precision rounds to the same float except in rare last-bit cases
// (the test allows one unit in the last place).
float __cdecl FloatPow(float x, float exponent) {
    return (float)pow((double)x, (double)exponent);
}

// 0x00186AD0. A triangle's normal: u x w for its first two sides, u = b - a and w = c - b, made a unit vector with
// RSQRTSS. The squared length is summed as (z*z + x*x) + y*y.
void __fastcall TriangleNormal(D3DVECTOR * out, const D3DVECTOR * a, const D3DVECTOR * b, const D3DVECTOR * c) {
    const float wx = c->x - b->x, wy = c->y - b->y, wz = c->z - b->z;
    const float ux = b->x - a->x, uy = b->y - a->y, uz = b->z - a->z;
    const float nx = uy * wz - wy * uz;
    const float ny = uz * wx - wz * ux;
    const float nz = ux * wy - wx * uy;
    const float scale = engine::reciprocal_sqrt_estimate(nz * nz + nx * nx + ny * ny);
    out->x = nx * scale;
    out->y = ny * scale;
    out->z = nz * scale;
}

JET2_ENGINE_END
