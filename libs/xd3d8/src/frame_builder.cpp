#include "frame_builder.h"

#include <utility>

#include "device.h"

namespace xd3d8::detail {

rhi::FrameList& frame() {
    Device& d = device();
    if (!d.recording_open) {
        d.recording = rhi::FrameList{};
        // Room for a frame like the last one, so recording does not regrow (and copy) the arena as it fills; the title
        // records about 3 MB of vertices and indices a frame (spec M3b §4.5 "Cost").
        d.recording.reserve(d.last_frame_arena_bytes, d.last_frame_draws);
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
    d.last_frame_arena_bytes = f.arena().size();
    d.last_frame_draws = f.draws().size();
    return std::move(d.recording);
}

}  // namespace xd3d8::detail
