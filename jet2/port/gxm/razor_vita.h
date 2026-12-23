// A Razor GPU capture of one frame (--razor-gpu <file>, --razor-frame <n>; SDK Tools guide 2.3).
#pragma once

#include <cstdint>

namespace jet2::gxm {

// Loads the capture module when JET2_RAZOR_GPU names a file. Before sceGxmInitialize (the guide's order).
void load_razor_capture();

// After frame `frame` has been queued for display: asks for the capture of the frame after it when that is the wanted
// one (JET2_RAZOR_FRAME, default 1200).
void razor_presented(uint32_t frame);

}  // namespace jet2::gxm
