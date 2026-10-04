#include "frame_builder.h"

#include <utility>

#include "device.h"

namespace xd3d8::detail {

rhi::FrameList& frame() {
    Device& d = device();
    if (!d.recording_open) {
        d.recording = rhi::FrameList{};
        d.recording.begin_frame(d.frames_presented + 1);
        d.recording.begin_pass(rhi::Target::Backbuffer, rhi::ClearOp{});
        d.recording_open = true;
    }
    return d.recording;
}

rhi::FrameList finish_frame() {
    Device& d = device();
    rhi::FrameList& f = frame();
    f.end_pass();
    f.present();
    d.recording_open = false;
    return std::move(d.recording);
}

}  // namespace xd3d8::detail
