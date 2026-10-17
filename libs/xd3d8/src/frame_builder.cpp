#include "frame_builder.h"

#include <algorithm>
#include <utility>

#include "device.h"
#include "texture_cache.h"

namespace xd3d8::detail {

rhi::FrameList& open_frame() {
    Device& d = device();
    if (!d.recording_open) {
        d.recording = acquire_recording_frame();
        d.recording.reset();
        // Reserve recurring draw bytes, not a previous frame's one-time texture uploads. Repeating a large upload
        // reservation across queued frames exhausted the Vita host heap (M15 device memory note).
        uint64_t hint = 0;
        if (d.recording.arena().capacity() < d.last_frame_draw_bytes) {
            const uint64_t bytes = d.last_frame_draw_bytes;
            constexpr uint64_t quantum = 1u << 20;
            // M15 memory note: adding 12.5% before MiB rounding pushed an
            // otherwise fitting title frame into a 9 MiB allocation. Large
            // hints use the next bucket directly, including spare room when
            // the preceding payload ends exactly at a bucket boundary.
            hint = bytes >= quantum ? bytes + quantum - bytes % quantum
                                    : (bytes + bytes / 8 + 3) & ~uint64_t(3);
        }
        // An acquired arena may already fit. Keep its existing spare room instead of reallocating for a new hint.
        d.recording.reserve(size_t(std::min(hint, uint64_t(d.recording.arena().max_size()))), d.last_frame_draws);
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
    uint64_t draw_bytes = 0;
    for (const auto& draw : f.draws()) {
        // Each copied vertex/index range starts on a four-byte boundary (rhi::FrameList::allocate).
        draw_bytes += (uint64_t(draw.vertices.size) + 3) & ~uint64_t(3);
        draw_bytes += (uint64_t(draw.indices.size) + 3) & ~uint64_t(3);
    }
    // Shared ranges can make the sum larger than the actual arena; this is only an allocation hint.
    d.last_frame_draw_bytes = size_t(std::min(draw_bytes, uint64_t(f.arena().size())));
    d.last_frame_draws = f.draws().size();
    return std::move(d.recording);
}

}  // namespace xd3d8::detail
