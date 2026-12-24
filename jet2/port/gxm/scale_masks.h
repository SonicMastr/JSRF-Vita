// What a draw's pixel constants say about the texture scales, which changes only when the constants do: per stage,
// whether its blur step is 0 and whether its scale is (1, 1). blur_is_off and scale_is_one (programs.h) read the four
// stages and the shader's bank entry at every draw; with these a draw answers from two bytes (M49, JET2_M49_ANSWERS).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "records.h"

namespace jet2::gxm {

struct ScaleMasks {
    bool given = false;      // the constants hold textureScale
    uint8_t no_step = 0;     // bit n: textureScale[n].z == 0
    uint8_t unscaled = 0;    // bit n: textureScale[n].xy == (1, 1)
};

inline ScaleMasks scale_masks(const void* pixel_constants, size_t bytes) {
    ScaleMasks masks;
    if (pixel_constants == nullptr || bytes < kTextureScaleBytes + 4 * 16) return masks;
    masks.given = true;
    for (unsigned stage = 0; stage < 4; ++stage) {
        float scale[3];
        std::memcpy(scale, static_cast<const uint8_t*>(pixel_constants) + kTextureScaleBytes + 16 * stage,
                    sizeof scale);
        if (scale[2] == 0.0f) masks.no_step = static_cast<uint8_t>(masks.no_step | 1u << stage);
        if (scale[0] == 1.0f && scale[1] == 1.0f) masks.unscaled = static_cast<uint8_t>(masks.unscaled | 1u << stage);
    }
    return masks;
}

// blur_is_off, of a pixel shader that has a program without the blur taps and whose full program samples `samplers`.
inline bool blur_is_off(const ScaleMasks& masks, uint8_t samplers) {
    return masks.given && (samplers & 0xFu & ~masks.no_step) == 0;
}

// scale_is_one, of a pixel shader that has a program without the scale; `cubes`: a cube's coordinate is not scaled.
inline bool scale_is_one(const ScaleMasks& masks, uint8_t samplers, uint8_t cubes) {
    return masks.given && (samplers & ~cubes & 0xFu & ~masks.unscaled) == 0;
}

}  // namespace jet2::gxm
