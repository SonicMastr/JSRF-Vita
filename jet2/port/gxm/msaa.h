#pragma once
// 2x multisampling of the 3D picture (JET2_GXM_MSAA, off by default): smoother edges for more GPU time, to be measured.
// Only the scenes of the game's picture are multisampled; the chip resolves them as it stores the tiles (the colour
// surface's SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE, libgxm Reference, sceGxmColorSurfaceSetScaleMode), so the
// pictures in memory stay one colour a pixel.
#include <cstdint>

namespace jet2gxm {

// The size of the game's 640x480 back buffer and up: the screen's 960x544 and a boost's 768x580.
constexpr uint32_t kMsaaMinWidth = 640, kMsaaMinHeight = 480;
constexpr bool msaa_size(uint32_t width, uint32_t height) {
    return width >= kMsaaMinWidth && height >= kMsaaMinHeight;
}

// Whether a scene is multisampled while the switch is on: a colour target together with a depth buffer the game bound,
// of the picture's size. Not the scenes without the game's depth (HUD, blits, clears, the picture on the display) nor
// small targets (shadows).
constexpr bool scene_multisampled(bool colour_target, bool game_depth, uint32_t width, uint32_t height) {
    return colour_target && game_depth && msaa_size(width, height);
}

// The switch (msaa.cpp). The render thread reads it once a frame and keeps the answer for all the frame's scenes.
bool msaa_wanted();
// Whether this run can have it on at some time: only then is memory made for multisampled scenes.
bool msaa_possible();

}  // namespace jet2gxm
