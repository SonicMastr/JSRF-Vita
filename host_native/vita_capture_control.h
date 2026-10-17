#pragma once
#include <cstdint>

#ifndef JSRF_RAZOR_GPU_CAPTURE_FRAME
#define JSRF_RAZOR_GPU_CAPTURE_FRAME 0
#endif

namespace host {
// One renderer-owner instance per host run. No module or driver ownership.
class VitaCaptureControl {
public:
    VitaCaptureControl() = default;
    VitaCaptureControl(const VitaCaptureControl&) = delete;
    VitaCaptureControl& operator=(const VitaCaptureControl&) = delete;
    // Called by RenderLoopHooks::frame_presented after ++result.frames.
    // True means the void API was requested, not that capture completed.
    bool frame_presented(uint64_t successful_frames);
private:
#if JSRF_RAZOR_GPU_CAPTURE_FRAME > 0
    // Only a GPU-capture build requests one (vita_capture_control.cpp); elsewhere the field would be unused, which
    // Clang's -Wunused-private-field rejects under -Werror.
    bool requested_ = false;
#endif
};
}
