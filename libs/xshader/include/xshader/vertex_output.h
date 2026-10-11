#pragma once
// M3b facts sections 2/4: XDK output is window xyz and clip w. Shared by
// guest-side CPU recording and renderer-side owned-data fallback.
#include "vertex_math.h"
namespace xshader {
inline void window_to_clip(const float window[4], float width, float height, float depth_scale, float clip[4]) {
    const float w = detail::clamp_away_zero_inf(window[3]);
    // NV2A truncates window coordinates to its 1/16-pixel subpixel grid.
    const float x = std::trunc(window[0] * 16.0f) / 16.0f;
    const float y = std::trunc(window[1] * 16.0f) / 16.0f;
    const float ndc_x = 2.0f * x / width - 1.0f;
    const float ndc_y = 1.0f - 2.0f * y / height;
    const float depth = window[2] / depth_scale;
    clip[0] = ndc_x * w; clip[1] = ndc_y * w; clip[2] = depth * w; clip[3] = w;
}
} // namespace xshader
