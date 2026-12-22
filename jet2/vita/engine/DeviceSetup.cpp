// MUSASHI/DeviceSetup.cpp's assembly function (0x00156120) in C++.
#include "engine.h"

#include "MUSASHI/GraphicsInitialize.hpp"
#include "MUSASHI/MGameGL.hpp"

JET2_ENGINE_BEGIN

// 0x00156120. A packed colour as three floats, brightened by its fourth byte: that byte is read as SIGNED (0x80-0xFF
// are negative), 0 counts as 1, and the product with the reciprocal estimate of 255 (RCPSS) scales all three.
void __fastcall unpack3Scaled(D3DVECTOR * out, DWORD packed) {
    int alpha = (int)(packed >> 24);
    if (alpha == 0) alpha = 1;
    const float scale = (float)(int8_t)alpha * engine::reciprocal_estimate(255.0f);
    out->x = (float)(int)((packed >> 16) & 0xFF) * scale;
    out->y = (float)(int)((packed >> 8) & 0xFF) * scale;
    out->z = (float)(int)(packed & 0xFF) * scale;
}

JET2_ENGINE_END
