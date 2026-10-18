#include "frame_builder.h"

#include "device.h"
#include "texture_cache.h"

namespace xd3d8::detail {

void ensure_frame() {
    Device& d = device();
    if (d.recording_open) return;
    OpenFramePacket open;
    open.frame_number = d.frames_presented + 1;
    d.recorder.send(open);
    // The bound target's textures, made the first time (texture packets after the frame's BeginFrame, as today).
    d.pass_target = d.render_targets.target_for(d.render_target, d.depth_target, d.back[0], d.recorder,
                                                &new_texture_id);
    BeginPassPacket pass;
    pass.target = d.pass_target;
    d.recorder.send(pass);
    d.recording_open = true;
}

rhi::FrameList& frame() {
    ensure_frame();
    return device().back_recorder.recording();
}

void retarget() {
    Device& d = device();
    if (!d.recording_open) return;   // the next frame begins on whatever is bound then
    const rhi::Target target =
        d.render_targets.target_for(d.render_target, d.depth_target, d.back[0], d.recorder, &new_texture_id);
    if (target == d.pass_target) return;
    d.recorder.send(EndPassPacket{});
    d.pass_target = target;
    BeginPassPacket pass;
    pass.target = target;
    d.recorder.send(pass);
}

rhi::TextureId new_texture_id() {
    return textures().allocate_id();
}

void end_frame() {
    ensure_frame();
    device().recording_open = false;
}

rhi::FrameList finish_frame() {
    end_frame();
    return device().back_recorder.finish();
}

}  // namespace xd3d8::detail
