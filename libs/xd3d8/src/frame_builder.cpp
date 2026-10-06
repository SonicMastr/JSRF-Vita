#include "frame_builder.h"

#include <utility>

#include "device.h"
#include "texture_cache.h"

namespace xd3d8::detail {

rhi::FrameList& frame() {
    Device& d = device();
    if (!d.recording_open) {
        d.recording = rhi::FrameList{};
        // Room for a frame like the last one, so recording does not regrow (and copy) the arena as it fills; the title
        // records about 3 MB of vertices and indices a frame (spec M3b §4.5 "Cost").
        d.recording.reserve(d.last_frame_arena_bytes, d.last_frame_draws);
        d.recording.begin_frame(d.frames_presented + 1);
        d.pass_target = d.render_targets.target_for(d.render_target, d.depth_target, d.back[0], d.recording,
                                                    &new_texture_id);
        d.recording.begin_pass(d.pass_target, rhi::ClearOp{});
        d.recording_open = true;
    }
    return d.recording;
}

void retarget() {
    Device& d = device();
    if (!d.recording_open) return;   // the next frame() begins on whatever is bound then
    const rhi::Target target =
        d.render_targets.target_for(d.render_target, d.depth_target, d.back[0], d.recording, &new_texture_id);
    if (target == d.pass_target) return;
    d.recording.end_pass();
    d.pass_target = target;
    d.recording.begin_pass(target, rhi::ClearOp{});
}

rhi::TextureId new_texture_id() {
    return textures().allocate_id();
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
