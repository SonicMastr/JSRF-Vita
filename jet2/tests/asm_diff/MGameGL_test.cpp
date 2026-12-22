// MUSASHI/MGameGL.cpp: the assembly against jet2/vita/engine/MGameGL.cpp.
#include "asm_diff.h"

#include "MUSASHI/MGameGL.hpp"

float * __fastcall MultiplyForShader(float * a, float * b);

namespace engine_under_test {
float * __fastcall MultiplyForShader(float * a, float * b);
}

float g_shaderProduct[16];   // DeviceLights.cpp's, which this unit is tested without

using namespace asm_diff;

// Runs both versions from the same starting state. An input pointer may be g_shaderProduct itself.
static void compare(const char * what, float * a, float * b, const float * start, int trial) {
    float original[16];
    memcpy(g_shaderProduct, start, sizeof(g_shaderProduct));
    float * returned_original = MultiplyForShader(a, b);
    memcpy(original, g_shaderProduct, sizeof(original));

    memcpy(g_shaderProduct, start, sizeof(g_shaderProduct));
    float * returned_rewritten = engine_under_test::MultiplyForShader(a, b);
    expect_same(what, original, g_shaderProduct, sizeof(original), trial);
    expect_same("MultiplyForShader return", &returned_original, &returned_rewritten, sizeof(float *), trial);
}

int main() {
    for (int trial = 0; trial < 20000; trial++) {
        float a[16], b[16], start[16];
        fill(a, 16);
        fill(b, 16);
        fill(start, 16);
        compare("MultiplyForShader", a, b, start, trial);
        compare("MultiplyForShader a == b", a, a, start, trial);
        compare("MultiplyForShader a is the output", g_shaderProduct, b, start, trial);
        compare("MultiplyForShader b is the output", a, g_shaderProduct, start, trial);
        compare("MultiplyForShader both are the output", g_shaderProduct, g_shaderProduct, start, trial);
    }
    return finish("MGameGL");
}
