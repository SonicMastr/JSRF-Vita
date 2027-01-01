#pragma once
// Multisampling of the 3D picture, the settings menu's Anti-aliasing: smoother edges for more GPU time. Jet2's
// device.cpp asks for the samples when it makes the picture's depth buffers (gpu::TextureDesc::samples), and a scene
// takes its depth buffer's. The chip resolves them as it stores the tiles (the colour surface's
// SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE, libgxm Reference, sceGxmColorSurfaceSetScaleMode), so the pictures in
// memory stay one colour a pixel. Scenes without such a depth buffer (the HUD, blits, clears, shadows, the picture on
// the display) have one sample a pixel.
#include <cstdint>

namespace jet2gxm {

// The most a target can have that is asked for `wanted` samples a pixel: 1, 2 or 4 (SceGxmMultisampleMode).
constexpr uint32_t samples_possible(uint32_t wanted) { return wanted >= 4 ? 4 : wanted >= 2 ? 2 : 1; }

// Whether scenes take their depth buffer's samples now. Always, but for JET2_AB=JET2_GXM_MSAA, which compares a run's
// samples with none. The render thread reads it once a frame and keeps the answer for all the frame's scenes.
bool msaa_wanted();

}  // namespace jet2gxm
