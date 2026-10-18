#include "frame_arenas.h"

#include <cstring>

namespace gxm_smoke {

namespace {

// rhi::Backend::wait_arena_fence may return before the fence passed (a failed sceGxmNotificationWait); the render loop
// then asks again. Each wait names the newest submitted scene, which the GPU reaches, so a fence still pending after
// this many waits means the GPU stopped.
constexpr int kFenceWaits = 4;

}  // namespace

bool record_into_arena(const rhi::FrameList& source, rhi::FrameList& recording, std::string& err) {
    const rhi::ArenaBlock& block = recording.block();
    const size_t bytes = source.arena().size();
    if (!block.data || recording.arena().size() != 0) {
        err = "GXM smoke: a frame is recorded into an empty recording bound to a frame arena";
        return false;
    }
    if (bytes > block.bytes) {
        err = "GXM smoke: frame " + std::to_string(source.frame_number()) + " needs " + std::to_string(bytes) +
              " arena bytes, more than a frame arena holds (" + std::to_string(block.bytes) + ")";
        return false;
    }
    // FrameList::append starts a range at the next 4-byte boundary, which in an empty arena is offset 0.
    if (bytes != 0) recording.append(source.arena().data(), bytes);

    // The i-th command of a kind uses the i-th record of that kind (rhi.h, FrameList).
    size_t pass = 0, create = 0, update = 0, destroy = 0, clear = 0, draw = 0;
    for (const rhi::Command command : source.commands()) {
        switch (command) {
            case rhi::Command::BeginFrame: recording.begin_frame(source.frame_number()); break;
            case rhi::Command::BeginPass:
                recording.begin_pass(source.pass_target(pass), source.pass_clear(pass));
                ++pass;
                break;
            case rhi::Command::EndPass: recording.end_pass(); break;
            case rhi::Command::Present: recording.present(); break;
            case rhi::Command::CreateTexture: {
                const rhi::TextureCreate& created = source.texture_creates()[create++];
                recording.create_texture(created.id, created.desc);
                break;
            }
            case rhi::Command::UpdateTexture: {
                const rhi::TextureUpdate& level = source.texture_updates()[update++];
                if (!level.pixels) {
                    recording.update_texture(level.id, level.mip, level.data);   // in the arena: the same offset
                } else if (level.data.offset == 0 && level.data.size == level.pixels->size()) {
                    recording.update_texture(level.id, level.mip, level.pixels);   // the whole owned level, shared
                } else {
                    recording.update_texture(level.id, level.mip, source.texture_bytes(level), level.data.size);
                }
                break;
            }
            case rhi::Command::DestroyTexture: recording.destroy_texture(source.texture_destroys()[destroy++]); break;
            case rhi::Command::Clear: recording.clear(source.clears()[clear++]); break;
            case rhi::Command::Draw: recording.draw(source.draws()[draw++]); break;
        }
    }
    return true;
}

ArenaRecordings::ArenaRecordings(const std::vector<rhi::ArenaBlock>& blocks) : recordings_(blocks.size()) {
    for (size_t i = 0; i < blocks.size(); ++i) recordings_[i].bind_block(blocks[i]);
}

bool ArenaRecordings::execute(rhi::Backend& backend, const rhi::FrameList& frame, std::string& err) {
    if (recordings_.empty()) {
        err = "GXM smoke: no frame arena to record into";
        return false;
    }
    rhi::FrameList& recording = recordings_[next_];
    next_ = (next_ + 1) % recordings_.size();
    recording.reset();   // keeps the block (FrameList::reset)
    if (!record_into_arena(frame, recording, err)) return false;
    if (!backend.execute(recording, err)) return false;

    // Spec M17-D5a item 4: the GPU reads the runs drawn in place until this fence passes (0: nothing is read after
    // execute(), so the recording is free now). The wait names the newest submitted scene, which this fence is.
    const uint32_t fence = backend.arena_fence();
    for (int waits = 0; fence != 0 && !backend.arena_fence_passed(fence); ++waits) {
        if (waits == kFenceWaits) {
            err = "GXM smoke: the arena fence " + std::to_string(fence) + " of frame " +
                  std::to_string(frame.frame_number()) + " did not pass after " + std::to_string(kFenceWaits) + " waits";
            return false;
        }
        backend.wait_arena_fence(fence);
        ++fence_waits_;
    }
    // Free: overwrite what the frame used, as the next frame recorded into this arena would.
    const size_t used = recording.arena().size();
    if (used != 0) std::memset(recording.arena_bytes({0, static_cast<uint32_t>(used)}), kPoison, used);
    recording.reset();
    return true;
}

}  // namespace gxm_smoke
