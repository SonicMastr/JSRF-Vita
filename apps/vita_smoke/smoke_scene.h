#pragma once
// What the PS Vita smoke app shows and plays (spec M13 §3, M15; apps/vita_smoke/main.cpp). Pure functions over rhi
// frame lists and samples, so the desktop tests check them (tests/rhi/test_smoke_scene.cpp) and the app only loops.
//
// Each frame has two passes:
//   1. into a 128x128 target texture: a spinning quad with rainbow vertex colours, textured with a 2x2 checker through
//      the register-combiner program (R0 = T0 * V0, then the fixed-function final combiner);
//   2. into the back buffer: a dark blue clear, the target sampled back as a 256x256 square in the middle (the render
//      target path, spec M8-D3), one square per pad button along the bottom (lit in the button's colour while it is
//      held, dark grey otherwise), and a small white square the left stick moves.
#include <rhi/rhi.h>
#include <xplat/xplat.h>

#include <cstdint>

namespace smoke {

constexpr rhi::TextureId kCheckerTexture = 1;
constexpr rhi::TextureId kTargetTexture = 2;
constexpr rhi::TextureId kTargetDepth = 3;
constexpr uint32_t kTargetSize = 128;

// The pad buttons the squares show, left to right: the 8 digital buttons of xplat_pad_state::buttons, then the 8
// analog ones (XPLAT_PAD_A ... XPLAT_PAD_RIGHT_TRIGGER), 16 in all.
constexpr int kButtonCount = 16;
// Where square `button` lies in the 640x480 back buffer: x from the left, y from the top, both in pixels, kSquare wide.
constexpr int kSquare = 32;
int button_square_x(int button);
constexpr int kButtonSquareY = 424;
// Whether button `button` (0-15, in the order above) is held. An analog button counts above a third of its travel.
bool button_held(const xplat_pad_state& pad, int button);
// The RGB colour button `button` lights with, as bytes.
void button_color(int button, uint8_t rgb[3]);

// The whole frame `frame_number` for the pad's state. Frame 1 also creates the textures and uploads the checker; later
// frames only draw. Every frame is valid by rhi::validate.
rhi::FrameList build_frame(uint64_t frame_number, const xplat_pad_state& pad);

// Writes `frames` stereo frames (left and right equal) of a 440 Hz sine at `rate` frames per second and a quarter of
// full scale, starting at `phase` (0 to 1, a fraction of a cycle), which is advanced so the next call continues it.
void fill_tone(int16_t* samples, uint32_t frames, uint32_t rate, double& phase);

}  // namespace smoke
