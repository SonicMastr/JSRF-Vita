// MUSASHI/MGameGL.cpp's assembly function (0x0014DA30) in C++.
#include "engine.h"

#include "MUSASHI/MGameGL.hpp"

// The product in shader constant layout (four vectors; 0x00264C20), defined by DeviceLights.cpp.
extern float g_shaderProduct[16];

JET2_ENGINE_BEGIN

// 0x0014DA30. b * a for an `a` that only scales and moves, transposed as the vertex shaders take it. The result is
// g_shaderProduct and is returned. Row r of b gives column r of the output:
//     out[r]      = b[4r + 0] * a[0]
//     out[r + 4]  = b[4r + 1] * a[5]
//     out[r + 8]  = b[4r + 2] * a[10]
//     out[r + 12] = b[4r + 2] * a[11]
// and the last row (b's translation) also adds a[12], a[13], a[14] to its first three. Each row is read and computed
// whole before its four stores, row after row, as the assembly does, so an input may alias the output.
float * __fastcall MultiplyForShader(float * a, float * b) {
    float * out = g_shaderProduct;
    for (int row = 0; row < 3; row++) {
        const float * in = b + 4 * row;
        const float x = in[0] * a[0];
        const float y = in[1] * a[5];
        const float z = in[2] * a[10];
        const float w = in[2] * a[11];
        out[row] = x;
        out[row + 4] = y;
        out[row + 8] = z;
        out[row + 12] = w;
    }
    const float x = b[12] * a[0] + a[12];
    const float y = b[13] * a[5] + a[13];
    const float z = b[14] * a[10] + a[14];
    const float w = b[14] * a[11];
    out[3] = x;
    out[7] = y;
    out[11] = z;
    out[15] = w;
    return out;
}

JET2_ENGINE_END
