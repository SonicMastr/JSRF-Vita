// MUSASHI/SseHelpers.cpp: the assembly against jet2/port/engine/SseHelpers.cpp.
#include "asm_diff.h"

#include "MUSASHI/SseHelpers.hpp"
#include "MUSASHI/MGameGL.hpp"
#include "MUSASHI/GraphicsInitialize.hpp"

namespace engine_under_test {
D3DVECTOR * __fastcall elementMul(D3DVECTOR * out, D3DVECTOR * u, D3DVECTOR * v);
void __fastcall ElementMulAdd(float * out, float * a, float * b, float * c);
void __fastcall unpack3(D3DVECTOR * out, UINT packed);
void __fastcall unpack4(D3DVECTOR4 * out, UINT packed);
float __cdecl ReciprocalEstimate(float x);
float __cdecl FloatPow(float x, float exponent);
void __fastcall TriangleNormal(D3DVECTOR * out, const D3DVECTOR * a, const D3DVECTOR * b, const D3DVECTOR * c);
}

float g_floatResults[8];   // MMath.cpp's scratch cells, which this unit is tested without

using namespace asm_diff;

int main() {
    for (int trial = 0; trial < 20000; trial++) {
        float in[12];
        fill(in, 12);
        D3DVECTOR a[2], b[2];

        elementMul(&a[0], (D3DVECTOR *)&in[0], (D3DVECTOR *)&in[3]);
        engine_under_test::elementMul(&b[0], (D3DVECTOR *)&in[0], (D3DVECTOR *)&in[3]);
        expect_same("elementMul", &a[0], &b[0], 12, trial);

        // the output is the first input
        float alias_a[3] = {in[0], in[1], in[2]}, alias_b[3] = {in[0], in[1], in[2]};
        elementMul((D3DVECTOR *)alias_a, (D3DVECTOR *)alias_a, (D3DVECTOR *)&in[3]);
        engine_under_test::elementMul((D3DVECTOR *)alias_b, (D3DVECTOR *)alias_b, (D3DVECTOR *)&in[3]);
        expect_same("elementMul in place", alias_a, alias_b, 12, trial);

        ElementMulAdd((float *)&a[0], &in[0], &in[3], &in[6]);
        engine_under_test::ElementMulAdd((float *)&b[0], &in[0], &in[3], &in[6]);
        expect_same("ElementMulAdd", &a[0], &b[0], 12, trial);

        const UINT packed = next_bits();
        unpack3(&a[0], packed);
        engine_under_test::unpack3(&b[0], packed);
        expect_same("unpack3", &a[0], &b[0], 12, trial);

        D3DVECTOR4 four_a, four_b;
        unpack4(&four_a, packed);
        engine_under_test::unpack4(&four_b, packed);
        expect_same("unpack4", &four_a, &four_b, 16, trial);

        const float ra = ReciprocalEstimate(in[0]);
        const float rb = engine_under_test::ReciprocalEstimate(in[0]);
        expect_same("ReciprocalEstimate", &ra, &rb, 4, trial);

        // FYL2X and F2XM1 at the x87's precision against pow in double: one unit in the last place
        const float base = fabsf(in[1]) + 0.001f, exponent = in[2] * 0.05f;
        expect_close("FloatPow", FloatPow(base, exponent), engine_under_test::FloatPow(base, exponent), 1, trial);

        TriangleNormal(&a[0], (D3DVECTOR *)&in[0], (D3DVECTOR *)&in[3], (D3DVECTOR *)&in[6]);
        engine_under_test::TriangleNormal(&b[0], (D3DVECTOR *)&in[0], (D3DVECTOR *)&in[3], (D3DVECTOR *)&in[6]);
        expect_same("TriangleNormal", &a[0], &b[0], 12, trial);
    }
    return finish("SseHelpers");
}
